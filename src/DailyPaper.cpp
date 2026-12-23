#include "DailyPaper.h"

#include <FsHelpers.h>
#include <HalStorage.h>
#include <Logging.h>

#include <cstdlib>
#include <vector>

#include "RecentBooksStore.h"
#include "util/BookCacheUtils.h"
#include "util/PluginHttp.h"

namespace daily_paper {

namespace {
// Bounds the names and paths held in memory. More than the largest `keep`.
constexpr size_t kMaxEditions = 64;

// Paths of the editions Today's Paper downloaded, one per line, oldest first.
constexpr const char* kDownloadsPath = "/.crosssmudge/daily-paper-downloads.txt";

std::vector<std::string> readDownloads() {
  if (!Storage.exists(kDownloadsPath)) return {};
  return parseDownloads(Storage.readFile(kDownloadsPath).c_str());
}

void writeDownloads(const std::vector<std::string>& paths) {
  std::string text;
  for (const std::string& path : paths) {
    text += path;
    text += '\n';
  }
  if (!Storage.writeFile(kDownloadsPath, String(text.c_str()))) LOG_ERR("PAPER", "Could not save the download list");
}
}  // namespace

#if CROSSSMUDGE_APP_CAP_PAPER_PLUGIN
void recordDownload(const std::string& path) {
  std::vector<std::string> paths = readDownloads();
  addDownload(paths, path, kMaxEditions);
  writeDownloads(paths);
}
#endif

// The reader's own extension checks, already in the image.
bool isReadableFile(const std::string& filename) {
  return FsHelpers::hasEpubExtension(filename) || FsHelpers::hasXtcExtension(filename) ||
         FsHelpers::hasTxtExtension(filename) || FsHelpers::hasMarkdownExtension(filename);
}

bool isConfigured() { return Storage.exists(kConfigPath); }

bool loadConfig(Config& out) {
  // The config is a flat JSON object, the same shape as a plugin's
  // config.json, so reuse that reader: the X3/X4 image has no room for
  // another one.
  pluginhttp::Headers fields;
  pluginhttp::loadConfigFile(kConfigPath, fields);
  if (fields.empty()) return false;

  Config config;
  for (const auto& [key, value] : fields) {
    if (key == "folder") {
      config.folder = value;
    } else if (key == "name") {
      config.name = value;
#if CROSSSMUDGE_APP_CAP_PAPER_PLUGIN
    } else if (key == "plugin") {
      config.plugin = value;
#endif
    } else if (key == "keep") {
      const long keep = strtol(value.c_str(), nullptr, 10);
      config.keep = static_cast<uint8_t>(keep < 0 ? 0 : (keep > 60 ? 60 : keep));
    }
  }
  while (config.folder.size() > 1 && config.folder.back() == '/') config.folder.pop_back();
  if (config.folder.empty() || config.folder[0] != '/' || config.folder.find("..") != std::string::npos) return false;
  out = std::move(config);
  return true;
}

std::string newestEdition(const Config& config) {
  HalFile dir = Storage.open(config.folder.c_str());
  if (!dir || !dir.isDirectory()) {
    if (dir) dir.close();
    return {};
  }
  std::vector<std::string> downloads;
  if (config.keep > 0) downloads = readDownloads();
  Editions editions;
  char name[128];
  for (HalFile file = dir.openNextFile(); file; file = dir.openNextFile()) {
    const bool isDir = file.isDirectory();
    const size_t len = file.getName(name, sizeof(name));
    file.close();
    if (!isDir && len > 0) collectEdition(editions, name, config.folder, config.name, downloads, kMaxEditions);
  }
  dir.close();
  if (editions.newest.empty()) return {};

  const std::string prefix = config.folder == "/" ? config.folder : config.folder + "/";
  const size_t recorded = downloads.size();
  for (size_t i = config.keep; config.keep > 0 && i < editions.deletable.size(); ++i) {
    const std::string path = prefix + editions.deletable[i];
    clearBookCache(path);
    RECENT_BOOKS.removeByPath(path);
    if (!Storage.remove(path.c_str())) continue;
    LOG_INF("PAPER", "Deleted %s", path.c_str());
    forgetDownload(downloads, path);
  }
  if (downloads.size() != recorded) writeDownloads(downloads);
  return prefix + editions.newest;
}

}  // namespace daily_paper
