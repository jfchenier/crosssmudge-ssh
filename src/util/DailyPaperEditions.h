#pragma once

// Pure helpers for the "Today's paper" Home entry: which files in its folder
// are editions, which one is newest, and which old ones to delete. No SD
// access here, so the logic is covered by the native test in
// test/daily_paper_editions.

#include <strings.h>

#include <cstddef>
#include <cstring>
#include <string>
#include <vector>

namespace daily_paper {

// Position of the first "YYYY-MM-DD" in a file name, or npos. Editions are
// ordered by this date, so any naming works as long as it carries one:
// "Dayfold 2026-12-21.epub" and "Dayfold _ 2026-12-21 _ Nº 5.epub" alike.
inline size_t datePosition(const std::string& filename) {
  constexpr size_t kLen = 10;
  if (filename.size() < kLen) return std::string::npos;
  for (size_t start = 0; start + kLen <= filename.size(); ++start) {
    bool match = true;
    for (size_t i = 0; i < kLen && match; ++i) {
      const char c = filename[start + i];
      match = (i == 4 || i == 7) ? c == '-' : (c >= '0' && c <= '9');
    }
    // A date glued to more digits ("12026-12-21") is not a date.
    if (match && start > 0 && filename[start - 1] >= '0' && filename[start - 1] <= '9') match = false;
    if (match && start + kLen < filename.size() && filename[start + kLen] >= '0' && filename[start + kLen] <= '9')
      match = false;
    if (match) return start;
  }
  return std::string::npos;
}

// File types the reader opens; partial downloads (".part", ".tmp") never
// match. Implemented with FsHelpers in the firmware and by the native test.
bool isReadableFile(const std::string& filename);

// An edition is a readable file that starts with `name` (any file when `name`
// is empty) and carries a date. Anything else in the folder, such as books
// saved there by hand, is never opened or deleted.
inline bool isEditionFilename(const std::string& filename, const std::string& name) {
  return strncasecmp(filename.c_str(), name.c_str(), name.size()) == 0 && isReadableFile(filename) &&
         datePosition(filename) != std::string::npos;
}

// True when the file name carries `day` ("YYYY-MM-DD") as its date.
inline bool isFromDay(const std::string& filename, const char* day) {
  const size_t pos = datePosition(filename);
  return pos != std::string::npos && filename.compare(pos, 10, day) == 0;
}

// True when `a` is a newer edition than `b`: by date, then by name for two
// files of the same day.
inline bool isNewer(const std::string& a, const std::string& b) {
  const int byDate = a.compare(datePosition(a), 10, b, datePosition(b), 10);
  return byDate != 0 ? byDate > 0 : a > b;
}

// Keeps the editions among `filenames` and orders them newest first. An
// insertion sort: the list is at most a few dozen names, and it keeps
// std::sort's template code out of the tight ESP32-C3 image.
inline void sortEditions(std::vector<std::string>& filenames, const std::string& name) {
  size_t count = 0;
  for (size_t i = 0; i < filenames.size(); ++i) {
    if (!isEditionFilename(filenames[i], name)) continue;
    std::string item = std::move(filenames[i]);
    size_t j = count;
    for (; j > 0 && isNewer(item, filenames[j - 1]); --j) filenames[j] = std::move(filenames[j - 1]);
    filenames[j] = std::move(item);
    ++count;
  }
  filenames.resize(count);
}

}  // namespace daily_paper
