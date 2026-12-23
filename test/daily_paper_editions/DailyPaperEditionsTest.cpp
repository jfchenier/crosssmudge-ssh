#include <gtest/gtest.h>

#include "DailyPaperEditions.h"

// The firmware uses FsHelpers' checks; the test keeps to the header's
// dependencies with an equivalent.
bool daily_paper::isReadableFile(const std::string& filename) {
  for (const char* ext : {".epub", ".xtc", ".xtch", ".txt", ".md"}) {
    const size_t len = strlen(ext);
    if (filename.size() >= len && strcasecmp(filename.c_str() + filename.size() - len, ext) == 0) return true;
  }
  return false;
}

TEST(DailyPaperEditions, FindsTheDateAnywhereInTheName) {
  EXPECT_EQ(daily_paper::datePosition("Dayfold 2026-12-21.epub"), 8u);
  EXPECT_EQ(daily_paper::datePosition("Dayfold _ 2026-12-21 _ Nº 5.epub"), 10u);
  EXPECT_EQ(daily_paper::datePosition("2026-12-21.xtc"), 0u);
  EXPECT_EQ(daily_paper::datePosition("Dayfold Special.epub"), std::string::npos);
  EXPECT_EQ(daily_paper::datePosition("Dayfold 2026-1-210.epub"), std::string::npos);
  EXPECT_EQ(daily_paper::datePosition("Build 12026-12-211.epub"), std::string::npos);
}

TEST(DailyPaperEditions, OnlyDatedReadableFilesWithTheNameMatch) {
  EXPECT_TRUE(daily_paper::isEditionFilename("Dayfold 2026-12-21.epub", "Dayfold"));
  EXPECT_TRUE(daily_paper::isEditionFilename("dayfold _ 2026-12-21 _ Nº 5.EPUB", "Dayfold"));
  EXPECT_TRUE(daily_paper::isEditionFilename("Weekly 2026-12-21.xtc", ""));
  EXPECT_TRUE(daily_paper::isEditionFilename("Notes 2026-12-21.txt", ""));
  EXPECT_FALSE(daily_paper::isEditionFilename("Dayfold 2026-12-21.epub.part", "Dayfold"));
  EXPECT_FALSE(daily_paper::isEditionFilename("Dayfold 2026-12-21.pdf", "Dayfold"));
  EXPECT_FALSE(daily_paper::isEditionFilename("Dayfold Special.epub", "Dayfold"));
  EXPECT_FALSE(daily_paper::isEditionFilename("Other 2026-12-21.epub", "Dayfold"));
}

namespace {
using Names = std::vector<std::string>;

daily_paper::Editions collect(const Names& files, const std::string& name, const Names& downloads = {},
                              const std::string& folder = "/News", const size_t max = 64) {
  daily_paper::Editions out;
  for (const std::string& file : files) daily_paper::collectEdition(out, file, folder, name, downloads, max);
  return out;
}
}  // namespace

TEST(DailyPaperEditions, NewestFirstByDateThenName) {
  const auto e = collect({"Dayfold _ 2026-12-19 _ Nº 3.epub", "Dayfold 2026-12-21.epub", "notes.txt",
                          "Dayfold _ 2026-12-21 _ Nº 6.epub", "Dayfold _ 2026-12-20 _ Nº 4.epub", "Some Book.epub"},
                         "Dayfold");
  EXPECT_EQ(e.newest, "Dayfold _ 2026-12-21 _ Nº 6.epub");
  EXPECT_EQ(e.deletable, Names({"Dayfold _ 2026-12-21 _ Nº 6.epub", "Dayfold 2026-12-21.epub",
                                "Dayfold _ 2026-12-20 _ Nº 4.epub", "Dayfold _ 2026-12-19 _ Nº 3.epub"}));
}

TEST(DailyPaperEditions, EmptyNameOpensAnyDatedFileButDeletesNone) {
  const auto e = collect({"b 2026-01-02.txt", "a 2026-01-03.xtc", "c.epub", "z 2025-12-31.epub"}, "");
  EXPECT_EQ(e.newest, "a 2026-01-03.xtc");
  EXPECT_TRUE(e.deletable.empty());
  EXPECT_TRUE(collect({"c.epub"}, "").newest.empty());
}

TEST(DailyPaperEditions, WithoutANameOnlyDownloadedEditionsMayBeDeleted) {
  // The reader's own books neither go away nor use up one of the kept places.
  const auto e = collect({"Meditations 2021-05-03.epub", "D 2026-12-02.epub", "My notes 2026-12-06.epub",
                          "D 2026-12-05.epub", "D 2026-12-03.epub"},
                         "", {"/News/D 2026-12-02.epub", "/News/D 2026-12-03.epub", "/Other/D 2026-12-05.epub"});
  EXPECT_EQ(e.newest, "My notes 2026-12-06.epub");
  EXPECT_EQ(e.deletable, Names({"D 2026-12-03.epub", "D 2026-12-02.epub"}));
}

TEST(DailyPaperEditions, FindsTheNewestAndDownloadsInAFullFolder) {
  Names files = {"D 2020-01-01.epub"};
  char name[32];
  for (int i = 0; i < 200; ++i) {
    snprintf(name, sizeof(name), "Own 2024-%02d-%02d.epub", 1 + i / 28, 1 + i % 28);
    files.emplace_back(name);
  }
  files.emplace_back("D 2026-12-21.epub");  // last in the directory
  auto e = collect(files, "", {"/News/D 2020-01-01.epub"});
  EXPECT_EQ(e.newest, "D 2026-12-21.epub");
  EXPECT_EQ(e.deletable, Names({"D 2020-01-01.epub"}));
  e = collect(files, "Own");
  EXPECT_EQ(e.deletable.size(), 64u);  // bounded, and the newest ones
  EXPECT_EQ(e.deletable.front(), "Own 2024-08-04.epub");
}

TEST(DailyPaperEditions, MatchesADownloadHoweverItsFolderIsWritten) {
  for (const char* path : {"/News/D 2026-12-02.epub", "/News//D 2026-12-02.epub", "/news/d 2026-12-02.EPUB"}) {
    EXPECT_EQ(collect({"D 2026-12-02.epub"}, "", {path}).deletable.size(), 1u) << path;
  }
  EXPECT_EQ(collect({"D 2026-12-02.epub"}, "", {"/D 2026-12-02.epub"}, "/").deletable.size(), 1u);
  for (const char* path : {"/News/D 2026-12-02.epub2", "/News/D 2026-12-02.epu", "/NewsD 2026-12-02.epub", "", "/"}) {
    EXPECT_TRUE(collect({"D 2026-12-02.epub"}, "", {path}).deletable.empty()) << path;
  }
}

TEST(DailyPaperEditions, DownloadListKeepsTheLatest) {
  Names list = daily_paper::parseDownloads("/News/a.epub\r\n\n/News/b.epub\n/News/c.epub");
  EXPECT_EQ(list, Names({"/News/a.epub", "/News/b.epub", "/News/c.epub"}));
  EXPECT_TRUE(daily_paper::parseDownloads("").empty());
  daily_paper::addDownload(list, "/News//A.epub", 3);  // again: moves to the end
  EXPECT_EQ(list, Names({"/News/b.epub", "/News/c.epub", "/News//A.epub"}));
  daily_paper::addDownload(list, "/News/d.epub", 3);  // full: the oldest goes
  EXPECT_EQ(list, Names({"/News/c.epub", "/News//A.epub", "/News/d.epub"}));
  daily_paper::forgetDownload(list, "/News/a.epub");
  EXPECT_EQ(list, Names({"/News/c.epub", "/News/d.epub"}));
}

TEST(DailyPaperEditions, TellsTodaysEdition) {
  EXPECT_TRUE(daily_paper::isFromDay("Dayfold _ 2026-12-21 _ Nº 5.epub", "2026-12-21"));
  EXPECT_FALSE(daily_paper::isFromDay("Dayfold _ 2026-12-20 _ Nº 4.epub", "2026-12-21"));
  EXPECT_FALSE(daily_paper::isFromDay("Dayfold Special.epub", "2026-12-21"));
}
