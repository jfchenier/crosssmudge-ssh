#include "DailyPaper.h"

#include <ArduinoJson.h>
#include <HalClock.h>
#include <HalStorage.h>
#include <Logging.h>

#include <ctime>
#include <vector>

#include "CrossPointSettings.h"
#include "RecentBooksStore.h"
#include "util/BookCacheUtils.h"

namespace daily_paper {

namespace {
constexpr size_t kMaxConfigBytes = 2048;
// Folder listings are bounded so a huge folder cannot exhaust the heap.
constexpr size_t kMaxListedFiles = 64;

bool isHttpUrl(const std::string& url) { return url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0; }

// Names become part of a path, so keep them to one plain path component.
bool isSafeName(const std::string& name) {
  if (name.empty() || name.size() > 40 || name == "." || name == "..") return false;
  for (const char c : name) {
    if (c == '/' || c == '\\' || c == ':' || static_cast<unsigned char>(c) < 0x20) return false;
  }
  return true;
}
}  // namespace

bool isConfigured() { return Storage.exists(kConfigPath); }

bool loadConfig(Config& out) {
  if (!Storage.exists(kConfigPath)) {
    LOG_ERR("PAPER", "No config at %s", kConfigPath);
    return false;
  }
  // The config is a few hundred bytes; a stack buffer would be 2 KB, so read
  // it into a short-lived heap string instead.
  const String text = Storage.readFile(kConfigPath);
  if (text.length() == 0 || text.length() > kMaxConfigBytes) {
    LOG_ERR("PAPER", "Config is empty or larger than %u bytes", static_cast<unsigned>(kMaxConfigBytes));
    return false;
  }
  JsonDocument doc;
  if (const auto err = deserializeJson(doc, text)) {
    LOG_ERR("PAPER", "Config is not valid JSON: %s", err.c_str());
    return false;
  }

  Config config;
  config.url = doc["url"] | "";
  if (!isHttpUrl(config.url)) {
    LOG_ERR("PAPER", "Config needs an http(s) \"url\"");
    return false;
  }
  if (doc["name"].is<const char*>()) config.name = doc["name"].as<const char*>();
  if (!isSafeName(config.name)) {
    LOG_ERR("PAPER", "Config \"name\" must be a plain file name");
    return false;
  }
  if (doc["folder"].is<const char*>()) config.folder = doc["folder"].as<const char*>();
  if (config.folder.empty() || config.folder[0] != '/' || config.folder.find("..") != std::string::npos) {
    LOG_ERR("PAPER", "Config \"folder\" must be an absolute path");
    return false;
  }
  while (config.folder.size() > 1 && config.folder.back() == '/') config.folder.pop_back();
  if (doc["keep"].is<int>()) {
    const int keep = doc["keep"].as<int>();
    config.keep = static_cast<uint8_t>(keep < 0 ? 0 : (keep > 60 ? 60 : keep));
  }
  config.username = doc["username"] | "";
  config.password = doc["password"] | "";
  out = std::move(config);
  return true;
}

bool today(Date& out) {
  uint16_t year = 0;
  uint8_t month = 0;
  uint8_t day = 0;
  uint8_t hour = 0;
  uint8_t minute = 0;
  // The RTC runs in UTC (see HalClock::getDateTime); SETTINGS holds the offset.
  if (halClock.isAvailable() && halClock.getDateTime(year, month, day, hour, minute) &&
      localDateFromUnix(unixFromUtcFields(year, month, day, hour, minute), SETTINGS.clockUtcOffsetQ, out)) {
    return true;
  }
  return localDateFromUnix(static_cast<int64_t>(time(nullptr)), SETTINGS.clockUtcOffsetQ, out);
}

void pruneEditions(const Config& config) {
  if (config.keep == 0) return;
  HalFile dir = Storage.open(config.folder.c_str());
  if (!dir || !dir.isDirectory()) {
    if (dir) dir.close();
    return;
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

  for (const std::string& filename : editionsToPrune(std::move(names), config.name, config.keep)) {
    const std::string path = config.folder + "/" + filename;
    clearBookCache(path);
    RECENT_BOOKS.removeByPath(path);
    if (Storage.remove(path.c_str())) {
      LOG_INF("PAPER", "Deleted old edition %s", path.c_str());
    } else {
      LOG_ERR("PAPER", "Could not delete %s", path.c_str());
    }
  }
}

}  // namespace daily_paper
