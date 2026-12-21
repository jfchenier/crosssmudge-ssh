#pragma once

// Pure helpers for the "Today's paper" Home entry: which files in its folder
// are editions, which one is newest, and which old ones to delete. No SD
// access here, so the logic is covered by the native test in
// test/daily_paper_editions.

#include <algorithm>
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

inline bool startsWithIgnoreCase(const std::string& text, const std::string& prefix) {
  if (text.size() < prefix.size()) return false;
  for (size_t i = 0; i < prefix.size(); ++i) {
    char a = text[i];
    char b = prefix[i];
    if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
    if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
    if (a != b) return false;
  }
  return true;
}

// File types the reader opens. Partial downloads (".part", ".tmp") never match.
inline bool isReadableFile(const std::string& filename) {
  const size_t dot = filename.rfind('.');
  if (dot == std::string::npos) return false;
  std::string ext = filename.substr(dot + 1);
  for (char& c : ext) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return ext == "epub" || ext == "xtc" || ext == "xtch" || ext == "txt" || ext == "md";
}

// An edition is a readable file that starts with `name` (any file when `name`
// is empty) and carries a date. Anything else in the folder, such as books
// saved there by hand, is never opened or deleted.
inline bool isEditionFilename(const std::string& filename, const std::string& name) {
  return startsWithIgnoreCase(filename, name) && isReadableFile(filename) &&
         datePosition(filename) != std::string::npos;
}

// The editions among `filenames`, newest first: by date, then by name for two
// files of the same day.
inline std::vector<std::string> sortedEditions(std::vector<std::string> filenames, const std::string& name) {
  std::vector<std::string> editions;
  editions.reserve(filenames.size());
  for (auto& filename : filenames) {
    if (isEditionFilename(filename, name)) editions.push_back(std::move(filename));
  }
  std::sort(editions.begin(), editions.end(), [](const std::string& a, const std::string& b) {
    const int byDate = a.compare(datePosition(a), 10, b, datePosition(b), 10);
    return byDate != 0 ? byDate > 0 : a > b;
  });
  return editions;
}

// Given editions sorted newest first, the ones beyond the newest `keep`.
// keep == 0 disables pruning.
inline std::vector<std::string> editionsToPrune(const std::vector<std::string>& newestFirst, const size_t keep) {
  if (keep == 0 || newestFirst.size() <= keep) return {};
  return std::vector<std::string>(newestFirst.begin() + static_cast<std::ptrdiff_t>(keep), newestFirst.end());
}

}  // namespace daily_paper
