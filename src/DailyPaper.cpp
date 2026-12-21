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
  HalFile file;
  if (!Storage.openFileForRead("PAPER", kConfigPath, file)) return false;
  const size_t size = file.fileSize();
  if (size > kMaxConfigBytes) {
    file.close();
    LOG_ERR("PAPER", "Config is larger than %u bytes", static_cast<unsigned>(kMaxConfigBytes));
    return false;
  }
  // Parse straight from the file: the config is tiny and needs no text copy.
  JsonDocument doc;
  DeserializationError err(DeserializationError::EmptyInput);
  if (size > 0) err = deserializeJson(doc, file);
  file.close();
  if (err) {
    LOG_ERR("PAPER", "Config is not valid JSON: %s", err.c_str());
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
    LOG_INF("PAPER", "No folder %s yet", config.folder.c_str());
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

  const std::vector<std::string> editions = sortedEditions(std::move(names), config.name);
  if (editions.empty()) return {};

  for (const std::string& filename : editionsToPrune(editions, config.keep)) {
    const std::string path = config.folder + "/" + filename;
    clearBookCache(path);
    RECENT_BOOKS.removeByPath(path);
    if (Storage.remove(path.c_str())) {
      LOG_INF("PAPER", "Deleted old edition %s", path.c_str());
    } else {
      LOG_ERR("PAPER", "Could not delete %s", path.c_str());
    }
  }
  return config.folder + "/" + editions.front();
}

}  // namespace daily_paper
