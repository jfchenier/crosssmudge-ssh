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

TEST(DailyPaperEditions, NewestFirstByDateThenName) {
  std::vector<std::string> files = {
      "Dayfold _ 2026-12-19 _ Nº 3.epub", "Dayfold 2026-12-21.epub",          "notes.txt",
      "Dayfold _ 2026-12-21 _ Nº 6.epub", "Dayfold _ 2026-12-20 _ Nº 4.epub", "Some Book.epub"};
  daily_paper::sortEditions(files, "Dayfold");
  ASSERT_EQ(files.size(), 4u);
  EXPECT_EQ(files[0], "Dayfold _ 2026-12-21 _ Nº 6.epub");
  EXPECT_EQ(files[1], "Dayfold 2026-12-21.epub");
  EXPECT_EQ(files[2], "Dayfold _ 2026-12-20 _ Nº 4.epub");
  EXPECT_EQ(files[3], "Dayfold _ 2026-12-19 _ Nº 3.epub");
}

TEST(DailyPaperEditions, EmptyNameMatchesAnyDatedFile) {
  std::vector<std::string> files = {"b 2026-01-02.txt", "a 2026-01-03.xtc", "c.epub", "z 2025-12-31.epub"};
  daily_paper::sortEditions(files, "");
  ASSERT_EQ(files.size(), 3u);
  EXPECT_EQ(files[0], "a 2026-01-03.xtc");
  EXPECT_EQ(files[2], "z 2025-12-31.epub");
}

TEST(DailyPaperEditions, TellsTodaysEdition) {
  EXPECT_TRUE(daily_paper::isFromDay("Dayfold _ 2026-12-21 _ Nº 5.epub", "2026-12-21"));
  EXPECT_FALSE(daily_paper::isFromDay("Dayfold _ 2026-12-20 _ Nº 4.epub", "2026-12-21"));
  EXPECT_FALSE(daily_paper::isFromDay("Dayfold Special.epub", "2026-12-21"));
}
