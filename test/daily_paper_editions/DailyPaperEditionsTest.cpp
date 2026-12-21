#include <gtest/gtest.h>

#include "DailyPaperEditions.h"

using daily_paper::Date;

TEST(DailyPaperEditions, LocalDateAppliesOffset) {
  // 2026-12-21 03:30 UTC.
  const int64_t t = daily_paper::unixFromUtcFields(2026, 12, 21, 3, 30);
  Date d;
  ASSERT_TRUE(daily_paper::localDateFromUnix(t, 48, d));
  EXPECT_EQ(d.year, 2026);
  EXPECT_EQ(d.month, 12);
  EXPECT_EQ(d.day, 21);
  // UTC-5 (Montreal winter) is still the 20th.
  ASSERT_TRUE(daily_paper::localDateFromUnix(t, 48 - 20, d));
  EXPECT_EQ(d.day, 20);
  // UTC+1 at 23:59 UTC on Dec 31 is already the new year.
  const int64_t nye = daily_paper::unixFromUtcFields(2026, 12, 31, 23, 59);
  ASSERT_TRUE(daily_paper::localDateFromUnix(nye, 48 + 4, d));
  EXPECT_EQ(d.year, 2027);
  EXPECT_EQ(d.month, 1);
  EXPECT_EQ(d.day, 1);
}

TEST(DailyPaperEditions, UnsetClockIsRejected) {
  Date d;
  EXPECT_FALSE(daily_paper::localDateFromUnix(12345, 48, d));
}

TEST(DailyPaperEditions, LeapDayRoundTrips) {
  const int64_t t = daily_paper::unixFromUtcFields(2028, 2, 29, 12, 0);
  Date d;
  ASSERT_TRUE(daily_paper::localDateFromUnix(t, 48, d));
  EXPECT_EQ(d.month, 2);
  EXPECT_EQ(d.day, 29);
}

TEST(DailyPaperEditions, EditionPath) {
  EXPECT_EQ(daily_paper::editionPath("/News", "Dayfold", Date{2026, 1, 5}), "/News/Dayfold 2026-01-05.epub");
  EXPECT_EQ(daily_paper::editionPath("/News/", "Dayfold", Date{2026, 1, 5}), "/News/Dayfold 2026-01-05.epub");
}

TEST(DailyPaperEditions, OnlyDatedEditionsMatch) {
  EXPECT_TRUE(daily_paper::isEditionFilename("Dayfold 2026-12-21.epub", "Dayfold"));
  EXPECT_FALSE(daily_paper::isEditionFilename("Dayfold 2026-12-21.epub.part", "Dayfold"));
  EXPECT_FALSE(daily_paper::isEditionFilename("Dayfold Special.epub", "Dayfold"));
  EXPECT_FALSE(daily_paper::isEditionFilename("Other 2026-12-21.epub", "Dayfold"));
  EXPECT_FALSE(daily_paper::isEditionFilename("Dayfold 2026-1-210.epub", "Dayfold"));
}

TEST(DailyPaperEditions, PruneKeepsNewest) {
  const std::vector<std::string> files = {"Dayfold 2026-12-19.epub", "Dayfold 2026-12-21.epub", "notes.txt",
                                          "Dayfold 2026-12-18.epub", "Dayfold 2026-12-20.epub", "Some Book.epub"};
  const auto prune = daily_paper::editionsToPrune(files, "Dayfold", 2);
  ASSERT_EQ(prune.size(), 2u);
  EXPECT_EQ(prune[0], "Dayfold 2026-12-19.epub");
  EXPECT_EQ(prune[1], "Dayfold 2026-12-18.epub");
  EXPECT_TRUE(daily_paper::editionsToPrune(files, "Dayfold", 0).empty());
  EXPECT_TRUE(daily_paper::editionsToPrune(files, "Dayfold", 4).empty());
}
