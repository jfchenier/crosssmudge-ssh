#include "SshProfile.h"

#include <ArduinoJson.h>
#include <HalStorage.h>

#include <cstring>

namespace SshFiles {

std::vector<SshProfile> loadProfiles(std::string* error) {
  std::vector<SshProfile> out;
  if (!Storage.exists(kHosts)) return out;
  String json = Storage.readFile(kHosts);
  JsonDocument doc;
  if (deserializeJson(doc, json)) {
    if (error) *error = "hosts.json is not valid JSON";
    return out;
  }
  for (JsonVariantConst item : doc.as<JsonArrayConst>()) {
    SshProfile p;
    p.host = item["host"] | "";
    if (p.host.empty()) continue;
    p.user = item["user"] | "";
    p.name = item["name"] | p.host.c_str();
    const int port = item["port"] | 22;
    p.port = static_cast<uint16_t>(port > 0 && port < 65536 ? port : 22);
    out.push_back(std::move(p));
  }
  return out;
}

namespace {
// File values, in enum order.
constexpr const char* kOrientationKeys[TerminalPrefs::kOrientations] = {"landscape", "landscape-flipped", "portrait",
                                                                        "portrait-flipped"};
constexpr const char* kTextSizeKeys[TerminalPrefs::kTextSizes] = {"small", "medium", "large"};

template <size_t N>
int indexOf(const char* const (&keys)[N], const char* value) {
  for (size_t i = 0; i < N; i++) {
    if (strcmp(keys[i], value) == 0) return static_cast<int>(i);
  }
  return 0;
}
}  // namespace

TerminalPrefs loadTerminalPrefs() {
  TerminalPrefs prefs;
  if (!Storage.exists(kTerminalPrefs)) return prefs;
  String json = Storage.readFile(kTerminalPrefs);
  JsonDocument doc;
  if (deserializeJson(doc, json)) return prefs;
  prefs.orientation = static_cast<TerminalPrefs::Orientation>(indexOf(kOrientationKeys, doc["orientation"] | ""));
  prefs.textSize = static_cast<TerminalPrefs::TextSize>(indexOf(kTextSizeKeys, doc["textSize"] | ""));
  prefs.buttonHints = doc["buttonHints"] | true;
  return prefs;
}

void saveTerminalPrefs(const TerminalPrefs& prefs) {
  JsonDocument doc;
  doc["orientation"] = kOrientationKeys[static_cast<int>(prefs.orientation)];
  doc["textSize"] = kTextSizeKeys[static_cast<int>(prefs.textSize)];
  doc["buttonHints"] = prefs.buttonHints;
  std::string out;
  serializeJson(doc, out);
  Storage.ensureDirectoryExists(kDir);
  Storage.writeFile(kTerminalPrefs, String(out.c_str()));
}

}  // namespace SshFiles

const char* TerminalPrefs::label(Orientation o) {
  switch (o) {
    case Orientation::Landscape:
      return "Landscape";
    case Orientation::LandscapeFlipped:
      return "Landscape, flipped";
    case Orientation::Portrait:
      return "Portrait";
    case Orientation::PortraitFlipped:
      return "Portrait, flipped";
  }
  return "";
}

const char* TerminalPrefs::label(TextSize s) {
  switch (s) {
    case TextSize::Small:
      return "Small";
    case TextSize::Medium:
      return "Medium";
    case TextSize::Large:
      return "Large";
  }
  return "";
}
