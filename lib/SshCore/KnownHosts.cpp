#include "KnownHosts.h"

#include <cctype>

namespace sshcore {

namespace {

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

// Calls fn(lineStart, lineEnd, name, value) for each non-comment line.
template <typename Fn>
void forEachEntry(const std::string& text, Fn fn) {
  size_t pos = 0;
  while (pos < text.size()) {
    size_t end = text.find('\n', pos);
    if (end == std::string::npos) end = text.size();
    std::string line = text.substr(pos, end - pos);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const size_t sp = line.find(' ');
    if (!line.empty() && line[0] != '#' && sp != std::string::npos) {
      size_t valStart = line.find_first_not_of(' ', sp);
      std::string value = valStart == std::string::npos ? std::string() : line.substr(valStart);
      while (!value.empty() && value.back() == ' ') value.pop_back();
      if (fn(pos, end, line.substr(0, sp), value)) return;
    }
    pos = end + 1;
  }
}

}  // namespace

std::string KnownHosts::key(const std::string& host, uint16_t port) { return lower(host) + ":" + std::to_string(port); }

HostKeyStatus KnownHosts::check(const std::string& host, uint16_t port, const std::string& fingerprint) const {
  const std::string k = key(host, port);
  HostKeyStatus status = HostKeyStatus::Unknown;
  forEachEntry(text_, [&](size_t, size_t, const std::string& name, const std::string& value) {
    if (lower(name) != k) return false;
    status = value == fingerprint ? HostKeyStatus::Match : HostKeyStatus::Changed;
    return true;
  });
  return status;
}

bool KnownHosts::forget(const std::string& host, uint16_t port) {
  const std::string k = key(host, port);
  bool removed = false;
  size_t from = 0, to = 0;
  forEachEntry(text_, [&](size_t start, size_t end, const std::string& name, const std::string&) {
    if (lower(name) != k) return false;
    from = start;
    to = end < text_.size() ? end + 1 : end;
    removed = true;
    return true;
  });
  if (removed) text_.erase(from, to - from);
  return removed;
}

void KnownHosts::remember(const std::string& host, uint16_t port, const std::string& fingerprint) {
  forget(host, port);
  if (!text_.empty() && text_.back() != '\n') text_ += '\n';
  text_ += key(host, port) + " " + fingerprint + "\n";
}

}  // namespace sshcore
