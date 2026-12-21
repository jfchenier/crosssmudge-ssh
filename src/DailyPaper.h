#pragma once

#include <cstdint>
#include <string>

#include "util/DailyPaperEditions.h"

// "Today's paper": one Home entry that fetches a daily EPUB (for example a
// Dayfold edition from its /feed/latest.epub link), opens it, and deletes old
// editions. Configured by the user on the SD card; see docs/daily-paper.md.
namespace daily_paper {

constexpr const char* kConfigPath = "/.crosssmudge/daily-paper.json";

struct Config {
  std::string url;             // Required. Full URL of the newest edition (any token goes in the URL).
  std::string name = "Daily";  // Filename prefix: "<name> YYYY-MM-DD.epub".
  std::string folder = "/News";
  uint8_t keep = 7;      // Editions to keep, today's included. 0 keeps everything.
  std::string username;  // Optional HTTP Basic auth.
  std::string password;
};

// True when the config file exists; cheap enough for Home's onEnter().
bool isConfigured();

// Reads and validates the config. Logs and returns false when it is missing,
// unreadable or has no http(s) url.
bool loadConfig(Config& out);

// Today's local date from the RTC, or from the system clock once NTP has set
// it. Returns false when neither clock is trustworthy yet.
bool today(Date& out);

// Deletes editions beyond config.keep, with their reader cache and recent-books
// entry. Never touches files that are not "<name> YYYY-MM-DD.epub".
void pruneEditions(const Config& config);

}  // namespace daily_paper
