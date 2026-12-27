#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// HTTP(S) for Lua apps. Requests run one at a time on a background worker so
// the UI loop never blocks on the network; the app's loop polls for the
// result. TLS uses the ESP-IDF certificate bundle, as OTA and the App Store do.
namespace AppHttp {

constexpr size_t kDefaultMaxBytes = 16 * 1024;
constexpr size_t kHardMaxBytes = 128 * 1024;
constexpr uint32_t kDefaultTimeoutMs = 15000;
constexpr uint32_t kMaxTimeoutMs = 60000;

struct Request {
  std::string method = "GET";  // GET or POST
  std::string url;
  std::string body;
  std::vector<std::pair<std::string, std::string>> headers;
  size_t maxBytes = kDefaultMaxBytes;
  uint32_t timeoutMs = kDefaultTimeoutMs;
};

struct Response {
  bool ok = false;  // transport succeeded (any HTTP status)
  int status = 0;
  std::string body;
  // Names in lower case. Bounded, so a server can't fill the memory.
  std::vector<std::pair<std::string, std::string>> headers;
  bool truncated = false;  // body was cut at maxBytes
  std::string error;       // set when !ok
};

// Blocking request; follows up to 5 redirects for GET, never downgrades
// HTTPS to HTTP. Call from the worker, not the UI loop.
Response perform(const Request& req);

// Single-slot background worker.
// submit() returns false while a request is still in flight.
bool submit(Request req, uint32_t requestId);
bool busy();
// Returns true once with the finished request's id and response.
bool takeResult(uint32_t& requestId, Response& out);
// Forget any in-flight request; its result is dropped when it lands.
void abandon();

}  // namespace AppHttp
