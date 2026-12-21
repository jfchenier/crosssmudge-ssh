#include "AppPermissions.h"

#include <ArduinoJson.h>
#include <HalStorage.h>
#include <Logging.h>

#include <algorithm>
#include <cstring>

namespace app_permissions {

namespace {

constexpr const char* kDir = "/.crosssmudge";
constexpr const char* kFile = "/.crosssmudge/app-permissions.json";

struct Known {
  const char* name;
  const char* description;
};

constexpr Known kKnown[] = {
    {"keyboard", "Read what you type on a connected keyboard"},
    {"network", "Use Wi-Fi to connect to servers on the internet"},
    {"clipboard", "Read and change the clipboard shared with the SSH terminal"},
};

bool load(JsonDocument& doc) {
  if (!Storage.exists(kFile)) return false;
  const String text = Storage.readFile(kFile);
  return !deserializeJson(doc, text);
}

// ArduinoJson iterators are not standard iterators, so no std::any_of here.
bool contains(JsonArrayConst list, const std::string& perm) {
  for (JsonVariantConst v : list) {
    // cppcheck-suppress useStlAlgorithm
    if (v.is<const char*>() && perm == v.as<const char*>()) return true;
  }
  return false;
}

}  // namespace

bool isKnown(const std::string& permission) {
  return std::any_of(std::begin(kKnown), std::end(kKnown), [&](const Known& k) { return permission == k.name; });
}

const char* describe(const std::string& permission) {
  const auto it =
      std::find_if(std::begin(kKnown), std::end(kKnown), [&](const Known& k) { return permission == k.name; });
  return it != std::end(kKnown) ? it->description : "";
}

std::vector<std::string> missing(const std::string& appId, const std::vector<std::string>& requested) {
  JsonDocument doc;
  load(doc);
  JsonArrayConst allowed = doc[appId].as<JsonArrayConst>();
  std::vector<std::string> out;
  for (const std::string& perm : requested) {
    if (!isKnown(perm) || std::find(out.begin(), out.end(), perm) != out.end()) continue;
    if (!contains(allowed, perm)) out.push_back(perm);
  }
  return out;
}

bool allow(const std::string& appId, const std::vector<std::string>& permissions) {
  JsonDocument doc;
  load(doc);
  JsonArray list = doc[appId].is<JsonArray>() ? doc[appId].as<JsonArray>() : doc[appId].to<JsonArray>();
  for (const std::string& perm : permissions) {
    if (!contains(list, perm)) list.add(perm);
  }
  String out;
  serializeJson(doc, out);
  Storage.ensureDirectoryExists(kDir);
  if (!Storage.writeFile(kFile, out)) {
    LOG_ERR("APPS", "Could not save %s", kFile);
    return false;
  }
  return true;
}

}  // namespace app_permissions
