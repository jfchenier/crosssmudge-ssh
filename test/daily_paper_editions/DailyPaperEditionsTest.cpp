#include <gtest/gtest.h>

#include "DailyPaperEditions.h"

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
  const std::vector<std::string> files = {
      "Dayfold _ 2026-12-19 _ Nº 3.epub", "Dayfold 2026-12-21.epub",          "notes.txt",
      "Dayfold _ 2026-12-21 _ Nº 6.epub", "Dayfold _ 2026-12-20 _ Nº 4.epub", "Some Book.epub"};
  const auto editions = daily_paper::sortedEditions(files, "Dayfold");
  ASSERT_EQ(editions.size(), 4u);
  EXPECT_EQ(editions[0], "Dayfold _ 2026-12-21 _ Nº 6.epub");
  EXPECT_EQ(editions[1], "Dayfold 2026-12-21.epub");
  EXPECT_EQ(editions[2], "Dayfold _ 2026-12-20 _ Nº 4.epub");
  EXPECT_EQ(editions[3], "Dayfold _ 2026-12-19 _ Nº 3.epub");
}

TEST(DailyPaperEditions, PruneKeepsNewest) {
  const std::vector<std::string> files = {"Dayfold 2026-12-19.epub", "Dayfold 2026-12-21.epub", "notes.txt",
                                          "Dayfold 2026-12-18.epub", "Dayfold 2026-12-20.epub", "Some Book.epub"};
  const auto editions = daily_paper::sortedEditions(files, "Dayfold");
  const auto prune = daily_paper::editionsToPrune(editions, 2);
  ASSERT_EQ(prune.size(), 2u);
  EXPECT_EQ(prune[0], "Dayfold 2026-12-19.epub");
  EXPECT_EQ(prune[1], "Dayfold 2026-12-18.epub");
  EXPECT_TRUE(daily_paper::editionsToPrune(editions, 0).empty());
  EXPECT_TRUE(daily_paper::editionsToPrune(editions, 4).empty());
}
