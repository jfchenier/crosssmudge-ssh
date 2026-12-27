#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "activities/apps/lua/InkTextLayout.h"

using namespace ink::inkapp;

namespace {

// Every character is 10 px wide.
int32_t tenPixels(const void*, uint32_t) { return 160; }

struct Laid {
  std::vector<std::string> lines;
  int height;
  size_t consumed;
};

Laid lay(const std::string& text, int width, int height, Wrap wrap = Wrap::Word, Overflow overflow = Overflow::Clip) {
  LayoutOptions options;
  options.width = width;
  options.height = height;
  options.lineHeight = 20;
  options.lineGap = 5;
  options.wrap = wrap;
  options.overflow = overflow;
  const LayoutResult result = layoutText(text, options, {tenPixels, nullptr});
  Laid out{{}, result.height, result.consumed};
  for (const LayoutLine& line : result.lines) {
    out.lines.push_back(text.substr(line.start, line.end - line.start) + (line.ellipsis ? "~" : ""));
  }
  return out;
}

using Lines = std::vector<std::string>;

}  // namespace

TEST(InkTextLayout, WrapsAtSpacesAndCountsTheGaps) {
  const Laid out = lay("one two three", 70, 200);
  EXPECT_EQ(out.lines, (Lines{"one two", "three"}));
  EXPECT_EQ(out.height, 45);
  EXPECT_EQ(out.consumed, 13u);
}

TEST(InkTextLayout, KeepsBlankLinesAndNewlines) {
  EXPECT_EQ(lay("a\n\nb\n", 100, 200).lines, (Lines{"a", "", "b"}));
  EXPECT_TRUE(lay("", 100, 200).lines.empty());
}

TEST(InkTextLayout, StopsAtTheLastLineThatFits) {
  const Laid out = lay("one two six", 30, 45);
  EXPECT_EQ(out.lines, (Lines{"one", "two"}));
  EXPECT_EQ(out.consumed, 8u);  // the next page starts at "six"
  EXPECT_TRUE(lay("one", 30, 19).lines.empty());
}

TEST(InkTextLayout, SplitsAWordWiderThanTheBox) {
  EXPECT_EQ(lay("abcdefg", 30, 200).lines, (Lines{"abc", "def", "g"}));
  // Narrower than one character: still one per line, so paging always advances.
  EXPECT_EQ(lay("abc", 5, 200, Wrap::Word, Overflow::Visible).lines, (Lines{"a", "b", "c"}));
}

TEST(InkTextLayout, EndsWithAnEllipsisWhenTextIsLeft) {
  const Laid out = lay("one two three", 70, 20, Wrap::Word, Overflow::Ellipsis);
  EXPECT_EQ(out.lines, (Lines{"one tw~"}));
  EXPECT_EQ(out.consumed, 6u);
  EXPECT_EQ(lay("one", 70, 20, Wrap::Word, Overflow::Ellipsis).lines, (Lines{"one"}));
}

TEST(InkTextLayout, CutsALineThatMayNotWrap) {
  EXPECT_EQ(lay("abcdef", 40, 20, Wrap::None).lines, (Lines{"abcd"}));
  EXPECT_EQ(lay("abcdef", 40, 20, Wrap::None, Overflow::Visible).lines, (Lines{"abcdef"}));
  EXPECT_EQ(lay("abcdef", 40, 20, Wrap::None, Overflow::Ellipsis).lines, (Lines{"abc~"}));
}

TEST(InkTextLayout, BreaksBesideCjkButNotBeforePunctuation) {
  EXPECT_EQ(lay("你好世界", 20, 200).lines, (Lines{"你好", "世界"}));
  EXPECT_EQ(lay("你好世。界", 30, 200).lines, (Lines{"你好", "世。界"}));
}

TEST(InkTextLayout, KeepsMarksWithTheirLetter) {
  EXPECT_EQ(lay("abe\u0301", 30, 200, Wrap::Char).lines, (Lines{"ab", "e\u0301"}));
}

TEST(InkTextLayout, AlwaysAdvancesOverStrangeBytes) {
  const std::string text("a\0b\xFF\xE2\x82", 6);
  EXPECT_EQ(lay(text, 1000, 200).consumed, text.size());
}
