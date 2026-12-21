#pragma once

#include <cstdint>
#include <string>
#include <vector>

// A saved host from /.crosssmudge/ssh/hosts.json:
//   [{"name": "Home server", "host": "192.168.1.10", "port": 22, "user": "pi"}]
struct SshProfile {
  std::string name;
  std::string host;
  uint16_t port = 22;
  std::string user;
};

namespace SshFiles {
constexpr const char* kDir = "/.crosssmudge/ssh";
constexpr const char* kHosts = "/.crosssmudge/ssh/hosts.json";
constexpr const char* kKnownHosts = "/.crosssmudge/ssh/known_hosts";
constexpr const char* kPublicKey = "/.crosssmudge/ssh/id_ed25519.pub";

std::vector<SshProfile> loadProfiles(std::string* error);
}  // namespace SshFiles
