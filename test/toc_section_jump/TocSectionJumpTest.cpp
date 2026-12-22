#include <gtest/gtest.h>

#include <vector>

#include "TocSectionJump.h"

namespace {
int levelAt(void* ctx, const int index) { return (*static_cast<std::vector<int>*>(ctx))[index]; }

int jump(std::vector<int>& levels, const int from, const int direction) {
  return toc_section_jump::jump(from, static_cast<int>(levels.size()), direction, 1, &levelAt, &levels);
}
}  // namespace

// Front page, World (3 articles), Science (2 articles), Games.
std::vector<int> paper() { return {1, 1, 2, 2, 2, 1, 2, 2, 1}; }

TEST(TocSectionJump, ForwardSkipsArticles) {
  auto levels = paper();
  EXPECT_EQ(jump(levels, 0, 1), 1);
  EXPECT_EQ(jump(levels, 1, 1), 5);
  EXPECT_EQ(jump(levels, 3, 1), 5);
  EXPECT_EQ(jump(levels, 6, 1), 8);
}

TEST(TocSectionJump, ForwardAtLastSectionStays) {
  auto levels = paper();
  EXPECT_EQ(jump(levels, 8, 1), 8);
}

TEST(TocSectionJump, BackwardGoesToOwnSectionThenPrevious) {
  auto levels = paper();
  EXPECT_EQ(jump(levels, 7, -1), 5);
  EXPECT_EQ(jump(levels, 5, -1), 1);
  EXPECT_EQ(jump(levels, 1, -1), 0);
  EXPECT_EQ(jump(levels, 0, -1), 0);
}

TEST(TocSectionJump, EmptyToc) {
  std::vector<int> levels;
  EXPECT_EQ(jump(levels, 0, 1), 0);
}
