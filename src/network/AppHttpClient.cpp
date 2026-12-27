#include "AppHttpClient.h"

#include <Logging.h>
#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <strings.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstring>
#include <memory>
#include <mutex>

#include "network/HttpRedirectPolicy.h"
#include "network/WifiUtils.h"

#ifdef SIMULATOR
#include <thread>
#else
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#endif

namespace AppHttp {

namespace {

constexpr uint8_t kMaxRedirects = 5;
constexpr int kRxBuf = 2048;
constexpr int kTxBuf = 1024;

bool isRedirect(int status) {
  return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
}

constexpr size_t kMaxResponseHeaders = 32;
constexpr size_t kMaxHeaderValue = 512;

using Headers = std::vector<std::pair<std::string, std::string>>;

struct HopHeaders {
  std::string location;
  Headers all;
};

esp_err_t captureHeader(esp_http_client_event_t* evt) {
  auto* hop = static_cast<HopHeaders*>(evt->user_data);
  if (evt->event_id != HTTP_EVENT_ON_HEADER || !hop || !evt->header_key || !evt->header_value) return ESP_OK;
  if (strcasecmp(evt->header_key, "Location") == 0) hop->location.assign(evt->header_value);
  if (hop->all.size() < kMaxResponseHeaders && strlen(evt->header_value) <= kMaxHeaderValue) {
    std::string name = evt->header_key;
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return std::tolower(c); });
    hop->all.emplace_back(std::move(name), evt->header_value);
  }
  return ESP_OK;
}

Response fail(const char* message) {
  Response r;
  r.error = message;
  return r;
}

}  // namespace

Response perform(const Request& req) {
  HttpRedirectPolicy::Url origin;
  if (!HttpRedirectPolicy::parseUrl(req.url, origin)) return fail("invalid url (http:// or https:// only)");
  const bool isPost = req.method == "POST";
  if (!isPost && req.method != "GET") return fail("unsupported method");
#ifndef SIMULATOR
  if (!hasActiveStationWifiConnection()) return fail("wifi not connected");
#endif

  const size_t maxBytes = std::min(req.maxBytes == 0 ? kDefaultMaxBytes : req.maxBytes, kHardMaxBytes);
  std::string url = req.url;

  for (uint8_t hop = 0; hop <= kMaxRedirects; ++hop) {
    HttpRedirectPolicy::Url current;
    HttpRedirectPolicy::parseUrl(url, current);
    HopHeaders hopHeaders;
    const std::string& location = hopHeaders.location;

    esp_http_client_config_t config = {};
    config.url = url.c_str();
    config.method = isPost ? HTTP_METHOD_POST : HTTP_METHOD_GET;
    config.buffer_size = kRxBuf;
    config.buffer_size_tx = kTxBuf;
    config.timeout_ms = static_cast<int>(std::min(req.timeoutMs, kMaxTimeoutMs));
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.keep_alive_enable = false;
    config.event_handler = captureHeader;
    config.user_data = &hopHeaders;

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) return fail("out of memory");
    std::unique_ptr<std::remove_pointer_t<esp_http_client_handle_t>, esp_err_t (*)(esp_http_client_handle_t)> guard(
        client, esp_http_client_cleanup);

    esp_http_client_set_header(client, "User-Agent", "CrossSmudge-LuaApp");
    esp_http_client_set_header(client, "Connection", "close");
    for (const auto& h : req.headers) {
      esp_http_client_set_header(client, h.first.c_str(), h.second.c_str());
    }

    const int writeLen = isPost ? static_cast<int>(req.body.size()) : 0;
#ifdef SIMULATOR
    if (isPost) esp_http_client_set_post_field(client, req.body.data(), writeLen);
#endif
    if (esp_http_client_open(client, writeLen) != ESP_OK) return fail("connection failed");
#ifndef SIMULATOR
    if (isPost && writeLen > 0 && esp_http_client_write(client, req.body.data(), writeLen) != writeLen) {
      return fail("send failed");
    }
#endif

    if (esp_http_client_fetch_headers(client) < 0) return fail("no response");
    const int status = esp_http_client_get_status_code(client);

    if (!isPost && isRedirect(status) && !location.empty()) {
      const std::string next = HttpRedirectPolicy::buildRedirectUrl(url, location);
      HttpRedirectPolicy::Url target;
      if (!HttpRedirectPolicy::parseUrl(next, target)) return fail("bad redirect");
      if (!HttpRedirectPolicy::isAllowedRedirect(current, target)) return fail("refused https to http redirect");
      url = next;
      continue;
    }

    Response r;
    r.ok = true;
    r.status = status;
    r.headers = std::move(hopHeaders.all);
    char buf[512];
    while (true) {
      const int n = esp_http_client_read(client, buf, sizeof(buf));
      if (n < 0) return fail("read failed");
      if (n == 0) break;
      const size_t room = maxBytes - r.body.size();
      if (static_cast<size_t>(n) > room) {
        r.body.append(buf, room);
        r.truncated = true;
        break;
      }
      r.body.append(buf, static_cast<size_t>(n));
    }
    return r;
  }
  return fail("too many redirects");
}

namespace {

std::mutex g_mutex;
bool g_busy = false;
bool g_hasResult = false;
uint32_t g_generation = 0;  // bumped by abandon()
uint32_t g_requestId = 0;
Response g_result;

struct Job {
  Request req;
  uint32_t requestId;
  uint32_t generation;
};

void runJob(Job* job) {
  Response r = perform(job->req);
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (job->generation == g_generation) {
      g_result = std::move(r);
      g_requestId = job->requestId;
      g_hasResult = true;
    }
    g_busy = false;
  }
  delete job;
}

#ifndef SIMULATOR
void taskEntry(void* arg) {
  runJob(static_cast<Job*>(arg));
  vTaskDelete(nullptr);
}
#endif

}  // namespace

bool submit(Request req, uint32_t requestId) {
  auto* job = new Job{std::move(req), requestId, 0};
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_busy) {
      delete job;
      return false;
    }
    g_busy = true;
    g_hasResult = false;
    job->generation = g_generation;
  }
#ifdef SIMULATOR
  std::thread(runJob, job).detach();
#else
  // TLS handshakes (mbedTLS inside esp_http_client) need a deep stack.
  if (xTaskCreate(taskEntry, "app_http", 8192, job, 1, nullptr) != pdPASS) {
    LOG_ERR("HTTP", "Could not start app HTTP task");
    std::lock_guard<std::mutex> lock(g_mutex);
    g_busy = false;
    delete job;
    return false;
  }
#endif
  return true;
}

bool busy() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_busy;
}

bool takeResult(uint32_t& requestId, Response& out) {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (!g_hasResult) return false;
  g_hasResult = false;
  requestId = g_requestId;
  out = std::move(g_result);
  return true;
}

void abandon() {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_generation++;
  g_hasResult = false;
}

}  // namespace AppHttp
