#include "SshProfile.h"

#include <ArduinoJson.h>
#include <HalStorage.h>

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

}  // namespace SshFiles
