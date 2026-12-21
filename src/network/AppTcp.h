#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// Plain TCP sockets for Lua apps (the "net" module). Nothing here blocks the
// UI loop: name lookup and connect run on a short-lived background task, and
// poll() moves data between the sockets and per-socket buffers without
// waiting. Sockets are identified by small integer handles.
//
// There is no TLS here; apps that need HTTPS use the http module.
namespace AppTcp {

constexpr int kMaxSockets = 2;
constexpr size_t kMaxBuffered = 16 * 1024;  // per direction, per socket
constexpr uint32_t kDefaultConnectTimeoutMs = 10000;
constexpr uint32_t kMaxConnectTimeoutMs = 30000;

enum class State : uint8_t { Free, Connecting, Open, Closed, Error };

// Start connecting. Returns a handle (>= 0), or -1 with error set when no
// socket slot is free or the arguments are bad.
int open(const std::string& host, uint16_t port, uint32_t timeoutMs, std::string* error);

// Queue bytes to send. Returns false (and sets error) when the socket is not
// open or the send buffer would go past kMaxBuffered.
bool send(int handle, const char* data, size_t len, std::string* error);

// Take up to maxBytes received bytes. Returns how many were taken.
size_t receive(int handle, std::string& out, size_t maxBytes);
size_t available(int handle);
size_t pendingSend(int handle);

State state(int handle);
std::string errorText(int handle);

// Close and free the handle. Safe to call on any handle.
void close(int handle);
void closeAll();

// Call from the UI loop. Flushes send buffers and reads what has arrived.
// Returns true when anything changed (a state, or new received bytes).
bool poll();

}  // namespace AppTcp
