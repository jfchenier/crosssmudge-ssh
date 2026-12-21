#pragma once

#include <cstdint>
#include <string>

// Trust-on-first-use host key store, kept as a small text file on the SD
// card. One line per host: "host:port SHA256:fingerprint". Pure string
// logic so it is unit tested on the host; the caller reads and writes the
// file.
namespace sshcore {

enum class HostKeyStatus {
  Unknown,  // never seen: trust it and remember it
  Match,
  Changed,  // refuse to connect
};

class KnownHosts {
 public:
  explicit KnownHosts(std::string text = {}) : text_(std::move(text)) {}

  HostKeyStatus check(const std::string& host, uint16_t port, const std::string& fingerprint) const;
  // Add or replace the entry for host:port.
  void remember(const std::string& host, uint16_t port, const std::string& fingerprint);
  bool forget(const std::string& host, uint16_t port);

  const std::string& text() const { return text_; }

 private:
  static std::string key(const std::string& host, uint16_t port);
  std::string text_;
};

}  // namespace sshcore
