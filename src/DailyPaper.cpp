#include "DailyPaper.h"

#include <ArduinoJson.h>
#include <HalStorage.h>
#include <Logging.h>

#include <vector>

#include "RecentBooksStore.h"
#include "util/BookCacheUtils.h"

namespace daily_paper {

namespace {
constexpr size_t kMaxConfigBytes = 2048;
// Folder listings are bounded so a huge folder cannot exhaust the heap.
constexpr size_t kMaxListedFiles = 64;
}  // namespace

bool isConfigured() { return Storage.exists(kConfigPath); }

bool loadConfig(Config& out) {
  // Same std::string reader as the plugin token files, so no extra JSON
  // parser instantiation lands in the C3 image.
  std::string text;
  if (!Storage.readFileToString("PAPER", kConfigPath, kMaxConfigBytes, text)) return false;
  JsonDocument doc;
  if (deserializeJson(doc, text) != DeserializationError::Ok) {
    LOG_ERR("PAPER", "Config is not valid JSON");
    return false;
  }

  Config config;
  if (doc["folder"].is<const char*>()) config.folder = doc["folder"].as<const char*>();
  if (config.folder.empty() || config.folder[0] != '/' || config.folder.find("..") != std::string::npos) {
    LOG_ERR("PAPER", "Config \"folder\" must be an absolute path");
    return false;
  }
  while (config.folder.size() > 1 && config.folder.back() == '/') config.folder.pop_back();
  if (doc["name"].is<const char*>()) config.name = doc["name"].as<const char*>();
  if (doc["keep"].is<int>()) {
    const int keep = doc["keep"].as<int>();
    config.keep = static_cast<uint8_t>(keep < 0 ? 0 : (keep > 60 ? 60 : keep));
  }
  out = std::move(config);
  return true;
}

std::string newestEdition(const Config& config) {
  HalFile dir = Storage.open(config.folder.c_str());
  if (!dir || !dir.isDirectory()) {
    if (dir) dir.close();
    return {};
  }
  std::vector<std::string> names;
  names.reserve(16);
  char name[128];
  for (HalFile file = dir.openNextFile(); file; file = dir.openNextFile()) {
    const bool isDir = file.isDirectory();
    const size_t len = file.getName(name, sizeof(name));
    file.close();
    if (isDir || len == 0) continue;
    if (isEditionFilename(name, config.name)) names.emplace_back(name);
    if (names.size() >= kMaxListedFiles) break;
  }
  dir.close();

  sortEditions(names, config.name);
  if (names.empty()) return {};

  // Editions beyond the newest `keep`; keep == 0 keeps everything.
  for (size_t i = config.keep == 0 ? names.size() : config.keep; i < names.size(); ++i) {
    const std::string path = config.folder + "/" + names[i];
    clearBookCache(path);
    RECENT_BOOKS.removeByPath(path);
    if (Storage.remove(path.c_str())) {
      LOG_INF("PAPER", "Deleted old edition %s", path.c_str());
    } else {
      LOG_ERR("PAPER", "Could not delete %s", path.c_str());
    }
  }
  return config.folder + "/" + names.front();
}

}  // namespace daily_paper
