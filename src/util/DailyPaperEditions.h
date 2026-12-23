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
// is empty) and carries a date. Anything else in the folder is never opened or
// deleted; see collectEdition() for which editions may be deleted.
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

// Inserts `item` in a list ordered newest first and drops the oldest entry
// beyond `max`. An insertion sort: the lists are at most a few dozen names, and
// it keeps std::sort's template code out of the tight ESP32-C3 image.
inline void insertNewest(std::vector<std::string>& list, const std::string& item, const size_t max) {
  size_t at = 0;
  while (at < list.size() && !isNewer(item, list[at])) ++at;
  if (at >= max) return;
  list.insert(list.begin() + at, item);
  if (list.size() > max) list.pop_back();
}

// True when both paths name the same file: FAT ignores case, and a folder
// written with an extra '/' is still that folder.
inline bool samePath(const std::string& a, const std::string& b) {
  size_t i = 0;
  size_t j = 0;
  while (i < a.size() && j < b.size()) {
    if (strncasecmp(&a[i], &b[j], 1) != 0) return false;
    const bool slash = a[i] == '/';
    ++i;
    ++j;
    while (slash && i < a.size() && a[i] == '/') ++i;
    while (slash && j < b.size() && b[j] == '/') ++j;
  }
  return i == a.size() && j == b.size();
}

// The list of downloaded editions is a text file: one path per line, oldest
// first.
inline std::vector<std::string> parseDownloads(const char* text) {
  std::vector<std::string> paths;
  while (*text) {
    const size_t len = strcspn(text, "\r\n");
    if (len > 0) paths.emplace_back(text, len);
    text += len;
    text += strspn(text, "\r\n");
  }
  return paths;
}

inline void forgetDownload(std::vector<std::string>& downloads, const std::string& path) {
  for (size_t i = downloads.size(); i-- > 0;) {
    if (samePath(downloads[i], path)) downloads.erase(downloads.begin() + i);
  }
}

// Adds `path` as the latest download and forgets the oldest beyond `max`.
inline void addDownload(std::vector<std::string>& downloads, const std::string& path, const size_t max) {
  forgetDownload(downloads, path);
  downloads.push_back(path);
  while (downloads.size() > max) downloads.erase(downloads.begin());
}

struct Editions {
  std::string newest;                  // file name; empty when there is none
  std::vector<std::string> deletable;  // newest first; those beyond `keep` go
};

// Takes one file of the folder into account, in any order; at most `max` names
// are held however full the folder is. With a `name` every match may be
// deleted. Without one a dated file may just as well be a book of the reader's
// own, so only files Today's Paper downloaded itself (`downloads`) may be.
inline void collectEdition(Editions& out, const std::string& filename, const std::string& folder,
                           const std::string& name, const std::vector<std::string>& downloads, const size_t max) {
  if (!isEditionFilename(filename, name)) return;
  if (out.newest.empty() || isNewer(filename, out.newest)) out.newest = filename;
  bool deletable = !name.empty();
  for (size_t i = 0; i < downloads.size() && !deletable; ++i) {
    deletable = samePath(downloads[i], folder + "/" + filename);
  }
  if (deletable) insertNewest(out.deletable, filename, max);
}

}  // namespace daily_paper
