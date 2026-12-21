#pragma once

// Pure helpers for the "Today's paper" feature: dated edition filenames and
// choosing which old editions to delete. No SD or network access here, so the
// logic is covered by the native test in test/daily_paper_editions.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace daily_paper {

struct Date {
  uint16_t year = 0;
  uint8_t month = 0;
  uint8_t day = 0;
};

// Days since 1970-01-01 for a proleptic Gregorian date (Howard Hinnant's
// days_from_civil). Lets us apply a UTC offset to an RTC date without
// depending on the C library's timezone state.
inline int64_t daysFromCivil(int y, const unsigned m, const unsigned d) {
  y -= m <= 2 ? 1 : 0;
  const int era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return static_cast<int64_t>(era) * 146097 + static_cast<int64_t>(doe) - 719468;
}

inline Date civilFromDays(int64_t z) {
  z += 719468;
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = static_cast<unsigned>(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  const unsigned d = doy - (153 * mp + 2) / 5 + 1;
  const unsigned m = mp < 10 ? mp + 3 : mp - 9;
  const int64_t y = static_cast<int64_t>(yoe) + era * 400 + (m <= 2 ? 1 : 0);
  return Date{static_cast<uint16_t>(y), static_cast<uint8_t>(m), static_cast<uint8_t>(d)};
}

// Unix time is only trusted once a clock has been set; an unset ESP32 clock
// starts near 1970.
constexpr int64_t kMinValidUnixTime = 1704067200;  // 2024-01-01T00:00:00Z

// Local calendar date for a UTC Unix time and the app's biased quarter-hour
// offset (SETTINGS.clockUtcOffsetQ: 48 = UTC+0, 0 = UTC-12, 104 = UTC+14).
inline bool localDateFromUnix(const int64_t unixUtc, const uint8_t utcOffsetQuarterHoursBiased, Date& out) {
  if (unixUtc < kMinValidUnixTime) return false;
  const int quarterHours = static_cast<int>(utcOffsetQuarterHoursBiased > 104 ? 104 : utcOffsetQuarterHoursBiased) - 48;
  const int64_t local = unixUtc + static_cast<int64_t>(quarterHours) * 15 * 60;
  const int64_t days = local >= 0 ? local / 86400 : (local - 86399) / 86400;
  out = civilFromDays(days);
  return true;
}

inline int64_t unixFromUtcFields(const uint16_t year, const uint8_t month, const uint8_t day, const uint8_t hour,
                                 const uint8_t minute) {
  return daysFromCivil(year, month, day) * 86400 + static_cast<int64_t>(hour) * 3600 +
         static_cast<int64_t>(minute) * 60;
}

// "<folder>/<name> YYYY-MM-DD.epub". The ISO date sorts by name, which is
// what pruning relies on.
inline std::string editionPath(const std::string& folder, const std::string& name, const Date& date) {
  char dateText[16];
  snprintf(dateText, sizeof(dateText), "%04u-%02u-%02u", static_cast<unsigned>(date.year),
           static_cast<unsigned>(date.month), static_cast<unsigned>(date.day));
  std::string path;
  path.reserve(folder.size() + name.size() + 18);
  path += folder;
  if (path.empty() || path.back() != '/') path += '/';
  path += name;
  path += ' ';
  path += dateText;
  path += ".epub";
  return path;
}

// True for "<name> YYYY-MM-DD.epub" only. Anything else in the folder, such as
// books the user saved there by hand, is never touched.
inline bool isEditionFilename(const std::string& filename, const std::string& name) {
  constexpr size_t kSuffixLen = 1 + 10 + 5;  // " YYYY-MM-DD.epub"
  if (filename.size() != name.size() + kSuffixLen) return false;
  if (filename.compare(0, name.size(), name) != 0) return false;
  const char* p = filename.c_str() + name.size();
  if (p[0] != ' ') return false;
  for (int i = 1; i <= 10; ++i) {
    const bool dash = i == 5 || i == 8;
    if (dash ? p[i] != '-' : (p[i] < '0' || p[i] > '9')) return false;
  }
  return strcmp(p + 11, ".epub") == 0;
}

// Given the filenames in the edition folder, return the editions to delete so
// that only the newest `keep` remain. keep == 0 disables pruning.
inline std::vector<std::string> editionsToPrune(std::vector<std::string> filenames, const std::string& name,
                                                const size_t keep) {
  std::vector<std::string> editions;
  if (keep == 0) return editions;
  editions.reserve(filenames.size());
  for (auto& filename : filenames) {
    if (isEditionFilename(filename, name)) editions.push_back(std::move(filename));
  }
  if (editions.size() <= keep) return {};
  std::sort(editions.begin(), editions.end(), [](const std::string& a, const std::string& b) { return a > b; });
  editions.erase(editions.begin(), editions.begin() + static_cast<std::ptrdiff_t>(keep));
  return editions;
}

}  // namespace daily_paper
