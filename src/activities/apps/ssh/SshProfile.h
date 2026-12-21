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
constexpr const char* kTerminalPrefs = "/.crosssmudge/ssh/terminal.json";

std::vector<SshProfile> loadProfiles(std::string* error);
}  // namespace SshFiles

// How the terminal is shown, from /.crosssmudge/ssh/terminal.json:
//   {"orientation": "landscape", "textSize": "small", "buttonHints": true}
// Changed from the host list or with keyboard shortcuts while connected.
struct TerminalPrefs {
  enum class Orientation : uint8_t { Landscape, LandscapeFlipped, Portrait, PortraitFlipped };
  enum class TextSize : uint8_t { Small, Medium, Large };
  static constexpr int kOrientations = 4;
  static constexpr int kTextSizes = 3;

  Orientation orientation = Orientation::Landscape;
  TextSize textSize = TextSize::Small;
  bool buttonHints = true;  // labels for the front buttons along their edge

  static const char* label(Orientation o);
  static const char* label(TextSize s);
};

namespace SshFiles {
TerminalPrefs loadTerminalPrefs();
void saveTerminalPrefs(const TerminalPrefs& prefs);
}  // namespace SshFiles
