#include "AppTcp.h"

#include <Logging.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <mutex>

#ifdef SIMULATOR
#include <thread>
#else
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#endif

namespace AppTcp {

namespace {

constexpr size_t kReadChunk = 1024;

struct Slot {
  State state = State::Free;
  int fd = -1;
  uint32_t generation = 0;  // bumped on close, so a late connect result is dropped
  std::string error;
  std::string in;
  std::string out;
};

std::mutex g_mutex;
Slot g_slots[kMaxSockets];

struct ConnectJob {
  int handle;
  uint32_t generation;
  std::string host;
  uint16_t port;
  uint32_t timeoutMs;
};

bool valid(int handle) { return handle >= 0 && handle < kMaxSockets; }

// Blocking name lookup and connect with a timeout. Returns the connected,
// non-blocking fd, or -1 with error set.
int connectBlocking(const ConnectJob& job, std::string& error) {
  addrinfo hints{};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  addrinfo* res = nullptr;
  const std::string port = std::to_string(job.port);
  if (getaddrinfo(job.host.c_str(), port.c_str(), &hints, &res) != 0 || !res) {
    error = "could not resolve " + job.host;
    return -1;
  }
  int fd = -1;
  error = "could not connect";
  for (addrinfo* ai = res; ai; ai = ai->ai_next) {
    fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    if (fd < 0) continue;
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    int rc = connect(fd, ai->ai_addr, ai->ai_addrlen);
    if (rc != 0 && errno == EINPROGRESS) {
      fd_set wfds;
      FD_ZERO(&wfds);
      FD_SET(fd, &wfds);
      timeval tv{};
      tv.tv_sec = static_cast<time_t>(job.timeoutMs / 1000);
      tv.tv_usec = static_cast<suseconds_t>((job.timeoutMs % 1000) * 1000);
      const int ready = select(fd + 1, nullptr, &wfds, nullptr, &tv);
      if (ready > 0) {
        int soErr = 0;
        socklen_t len = sizeof(soErr);
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &soErr, &len);
        rc = soErr == 0 ? 0 : -1;
        if (soErr != 0) error = std::string("could not connect: ") + strerror(soErr);
      } else {
        rc = -1;
        error = ready == 0 ? "connect timed out" : "could not connect";
      }
    }
    if (rc == 0) break;
    ::close(fd);
    fd = -1;
  }
  freeaddrinfo(res);
  if (fd >= 0) {
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    error.clear();
  }
  return fd;
}

void runConnect(ConnectJob* job) {
  std::string error;
  const int fd = connectBlocking(*job, error);
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    Slot& s = g_slots[job->handle];
    if (s.generation == job->generation && s.state == State::Connecting) {
      s.fd = fd;
      s.state = fd >= 0 ? State::Open : State::Error;
      s.error = error;
    } else if (fd >= 0) {
      ::close(fd);  // closed while connecting
    }
  }
  delete job;
}

#ifndef SIMULATOR
void taskEntry(void* arg) {
  runConnect(static_cast<ConnectJob*>(arg));
  vTaskDelete(nullptr);
}
#endif

void closeSlotLocked(Slot& s) {
  if (s.fd >= 0) ::close(s.fd);
  s.fd = -1;
  s.state = State::Free;
  s.generation++;
  s.error.clear();
  std::string().swap(s.in);
  std::string().swap(s.out);
}

}  // namespace

int open(const std::string& host, uint16_t port, uint32_t timeoutMs, std::string* error) {
  if (host.empty() || host.size() > 253 || port == 0) {
    if (error) *error = "bad host or port";
    return -1;
  }
  if (timeoutMs == 0) timeoutMs = kDefaultConnectTimeoutMs;
  if (timeoutMs > kMaxConnectTimeoutMs) timeoutMs = kMaxConnectTimeoutMs;

  auto* job = new ConnectJob{-1, 0, host, port, timeoutMs};
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    for (int i = 0; i < kMaxSockets; i++) {
      if (g_slots[i].state == State::Free) {
        job->handle = i;
        break;
      }
    }
    if (job->handle < 0) {
      delete job;
      if (error) *error = "too many sockets";
      return -1;
    }
    Slot& s = g_slots[job->handle];
    s.state = State::Connecting;
    s.error.clear();
    job->generation = s.generation;
  }
  const int handle = job->handle;
#ifdef SIMULATOR
  std::thread(runConnect, job).detach();
#else
  // getaddrinfo and lwIP connect need a few KB of stack.
  if (xTaskCreate(taskEntry, "app_tcp", 4096, job, 1, nullptr) != pdPASS) {
    std::lock_guard<std::mutex> lock(g_mutex);
    closeSlotLocked(g_slots[handle]);
    delete job;
    if (error) *error = "could not start connect task";
    return -1;
  }
#endif
  return handle;
}

bool send(int handle, const char* data, size_t len, std::string* error) {
  if (!valid(handle)) return false;
  std::lock_guard<std::mutex> lock(g_mutex);
  Slot& s = g_slots[handle];
  if (s.state != State::Open) {
    if (error) *error = s.state == State::Connecting ? "not connected yet" : "not open";
    return false;
  }
  if (s.out.size() + len > kMaxBuffered) {
    if (error) *error = "send buffer full";
    return false;
  }
  s.out.append(data, len);
  return true;
}

size_t receive(int handle, std::string& out, size_t maxBytes) {
  if (!valid(handle)) return 0;
  std::lock_guard<std::mutex> lock(g_mutex);
  Slot& s = g_slots[handle];
  const size_t n = std::min(maxBytes, s.in.size());
  out.assign(s.in, 0, n);
  s.in.erase(0, n);
  return n;
}

size_t available(int handle) {
  if (!valid(handle)) return 0;
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_slots[handle].in.size();
}

size_t pendingSend(int handle) {
  if (!valid(handle)) return 0;
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_slots[handle].out.size();
}

State state(int handle) {
  if (!valid(handle)) return State::Free;
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_slots[handle].state;
}

std::string errorText(int handle) {
  if (!valid(handle)) return "";
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_slots[handle].error;
}

void close(int handle) {
  if (!valid(handle)) return;
  std::lock_guard<std::mutex> lock(g_mutex);
  closeSlotLocked(g_slots[handle]);
}

void closeAll() {
  std::lock_guard<std::mutex> lock(g_mutex);
  for (Slot& s : g_slots) {
    if (s.state != State::Free) closeSlotLocked(s);
  }
}

bool poll() {
  bool changed = false;
  std::lock_guard<std::mutex> lock(g_mutex);
  for (Slot& s : g_slots) {
    if (s.state != State::Open) continue;
    while (!s.out.empty()) {
      const ssize_t n = ::send(s.fd, s.out.data(), s.out.size(), MSG_DONTWAIT);
      if (n > 0) {
        s.out.erase(0, static_cast<size_t>(n));
        continue;
      }
      if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
      s.state = State::Error;
      s.error = std::string("send failed: ") + strerror(errno);
      changed = true;
      break;
    }
    // Reading stops while the app has not taken what arrived, which pushes
    // back on the sender through the TCP window.
    char buf[kReadChunk];
    while (s.state == State::Open && s.in.size() < kMaxBuffered) {
      const size_t want = std::min(sizeof(buf), kMaxBuffered - s.in.size());
      const ssize_t n = ::recv(s.fd, buf, want, MSG_DONTWAIT);
      if (n > 0) {
        s.in.append(buf, static_cast<size_t>(n));
        changed = true;
      } else if (n == 0) {
        s.state = State::Closed;
        s.error = "closed by the server";
        changed = true;
      } else {
        if (errno != EAGAIN && errno != EWOULDBLOCK) {
          s.state = State::Error;
          s.error = std::string("receive failed: ") + strerror(errno);
          changed = true;
        }
        break;
      }
    }
  }
  return changed;
}

}  // namespace AppTcp
