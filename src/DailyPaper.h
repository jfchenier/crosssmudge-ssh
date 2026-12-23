#pragma once

#include <AppCapabilities.h>

#include <cstdint>
#include <string>

#include "util/DailyPaperEditions.h"

// "Today's paper": one Home entry that opens the newest dated edition in a
// folder and deletes old ones. When today's edition is missing, a plugin catalog
// (such as jfchenier/dayfold-crosspoint-plugin) downloads the newest one; see
// PluginCatalogActivity::openPluginOnEnter(). Configured on the SD card; see
// docs/daily-paper.md.
namespace daily_paper {

constexpr const char* kConfigPath = "/.crosssmudge/daily-paper.json";

struct Config {
  std::string folder = "/News";
  std::string name;  // Optional file name start; empty means any dated file.
  uint8_t keep = 7;  // Editions to keep, the newest included. 0 keeps everything.
#if CROSSSMUDGE_APP_CAP_PAPER_PLUGIN
  // Plugin whose catalog supplies the newest edition when today's is missing;
  // empty opens the newest edition on the card whatever its date.
  std::string plugin = "dayfold";
#endif
};

// True when the config file exists; cheap enough for Home's onEnter().
bool isConfigured();

// Reads the config. Logs and returns false when it is missing or invalid; the
// caller then uses the defaults with keep = 0, so a broken file never deletes
// anything.
bool loadConfig(Config& out);

#if CROSSSMUDGE_APP_CAP_PAPER_PLUGIN
// Remembers a downloaded edition. Without config.name, only these are deleted.
void recordDownload(const std::string& path);
#endif

// Lists the folder, deletes editions beyond config.keep (with their reader
// cache and Recent Books entry; see collectEdition()), and returns the newest edition's path, or an
// empty string when the folder holds none.
std::string newestEdition(const Config& config);

}  // namespace daily_paper
