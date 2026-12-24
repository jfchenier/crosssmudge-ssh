#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "TermScreen.h"

using term::TermScreen;

namespace {

std::vector<std::string> rows(const TermScreen& t) {
  std::vector<std::string> out;
  for (int r = 0; r < t.rows(); r++) out.push_back(t.rowText(r));
  return out;
}

}  // namespace

TEST(TermScreen, PrintsAndWrapsText) {
  TermScreen t(5, 3);
  t.write("hello world");
  EXPECT_EQ(rows(t), (std::vector<std::string>{"hello", " worl", "d"}));
  EXPECT_EQ(t.cursorRow(), 2);
  EXPECT_EQ(t.cursorCol(), 1);
}

TEST(TermScreen, CursorStaysOnLastColumnUntilNextChar) {
  TermScreen t(5, 2);
  t.write("abcde");
  EXPECT_EQ(t.cursorRow(), 0);
  EXPECT_EQ(t.cursorCol(), 4);
  t.write("\r\n");
  EXPECT_EQ(t.cursorRow(), 1);  // no extra blank line from the pending wrap
  EXPECT_EQ(t.cursorCol(), 0);
}

TEST(TermScreen, CrLfAndScrollIntoScrollback) {
  TermScreen t(10, 2, 10);
  t.write("one\r\ntwo\r\nthree");
  EXPECT_EQ(rows(t), (std::vector<std::string>{"two", "three"}));
  ASSERT_EQ(t.scrollbackSize(), 1);
  t.scrollView(1);
  EXPECT_EQ(t.viewCell(0, 0).ch, static_cast<uint32_t>('o'));
  EXPECT_EQ(t.viewCell(0, 1).ch, static_cast<uint32_t>('t'));
  t.resetView();
  EXPECT_EQ(t.viewOffset(), 0);
}

TEST(TermScreen, Utf8Accents) {
  TermScreen t(10, 1);
  t.write("\xC3\xA9t\xC3\xA9");
  EXPECT_EQ(t.rowText(0), "\xC3\xA9t\xC3\xA9");
  EXPECT_EQ(t.cursorCol(), 3);
}

TEST(TermScreen, BackspaceAndEraseLine) {
  TermScreen t(10, 1);
  t.write("abcdef\b\b\x1b[K");
  EXPECT_EQ(t.rowText(0), "abcd");
}

TEST(TermScreen, CursorPositionAndEraseDisplay) {
  TermScreen t(6, 3);
  t.write("aaaaaabbbbbbcccccc");
  t.write("\x1b[2;3H\x1b[J");
  EXPECT_EQ(rows(t), (std::vector<std::string>{"aaaaaa", "bb", ""}));
  t.write("\x1b[2J\x1b[H");
  EXPECT_EQ(rows(t), (std::vector<std::string>{"", "", ""}));
  EXPECT_EQ(t.cursorRow(), 0);
  EXPECT_EQ(t.cursorCol(), 0);
}

TEST(TermScreen, RelativeCursorMoves) {
  TermScreen t(10, 5);
  t.write("\x1b[3;5H\x1b[2A\x1b[3D\x1b[C");
  EXPECT_EQ(t.cursorRow(), 0);
  EXPECT_EQ(t.cursorCol(), 2);
  t.write("\x1b[99B\x1b[99C");
  EXPECT_EQ(t.cursorRow(), 4);
  EXPECT_EQ(t.cursorCol(), 9);
}

TEST(TermScreen, InsertAndDeleteChars) {
  TermScreen t(8, 1);
  t.write("abcdef\x1b[1G\x1b[2P");
  EXPECT_EQ(t.rowText(0), "cdef");
  t.write("\x1b[2@XY");
  EXPECT_EQ(t.rowText(0), "XYcdef");
}

TEST(TermScreen, ScrollRegionKeepsStatusLine) {
  TermScreen t(6, 4, 10);
  t.write("\x1b[4;1Hstatus");
  t.write("\x1b[1;3r\x1b[1;1H");
  t.write("1\r\n2\r\n3\r\n4");
  EXPECT_EQ(rows(t), (std::vector<std::string>{"2", "3", "4", "status"}));
  EXPECT_EQ(t.scrollbackSize(), 1);
}

TEST(TermScreen, InsertDeleteLines) {
  TermScreen t(4, 4);
  t.write("a\r\nb\r\nc\r\nd");
  t.write("\x1b[2;1H\x1b[L");
  EXPECT_EQ(rows(t), (std::vector<std::string>{"a", "", "b", "c"}));
  t.write("\x1b[M");
  EXPECT_EQ(rows(t), (std::vector<std::string>{"a", "b", "c", ""}));
}

TEST(TermScreen, ReverseIndexAtTopScrollsDown) {
  TermScreen t(4, 3);
  t.write("a\r\nb\x1b[H\x1bM");
  EXPECT_EQ(rows(t), (std::vector<std::string>{"", "a", "b"}));
}

TEST(TermScreen, AltScreenRestoresMain) {
  TermScreen t(10, 2);
  t.write("shell$ ");
  t.write("\x1b[?1049h\x1b[Hvim");
  EXPECT_EQ(t.rowText(0), "vim");
  t.write("\x1b[?1049l");
  EXPECT_EQ(t.rowText(0), "shell$");
  EXPECT_EQ(t.cursorCol(), 7);
}

TEST(TermScreen, SgrInverseAndReset) {
  TermScreen t(4, 1);
  t.write("\x1b[7ma\x1b[0mb\x1b[1;38;5;196mc");
  EXPECT_EQ(t.cell(0, 0).attr, term::ATTR_INVERSE);
  EXPECT_EQ(t.cell(1, 0).attr, term::ATTR_NONE);
  EXPECT_EQ(t.cell(2, 0).attr, term::ATTR_BOLD);
}

TEST(TermScreen, BackgroundColours) {
  TermScreen t(8, 1);
  // Dark basic, bright, 256-colour and truecolour backgrounds fill the cell;
  // white and light grey do not; 49 and 0 end it.
  t.write("\x1b[44ma\x1b[49mb\x1b[104mc\x1b[48;5;24md\x1b[48;2;10;20;30me\x1b[47mf\x1b[48;5;254mg\x1b[0mh");
  EXPECT_EQ(t.cell(0, 0).attr, term::ATTR_BG);
  EXPECT_EQ(t.cell(1, 0).attr, term::ATTR_NONE);
  EXPECT_EQ(t.cell(2, 0).attr, term::ATTR_BG);
  EXPECT_EQ(t.cell(3, 0).attr, term::ATTR_BG);
  EXPECT_EQ(t.cell(4, 0).attr, term::ATTR_BG);
  EXPECT_EQ(t.cell(5, 0).attr, term::ATTR_NONE);
  EXPECT_EQ(t.cell(6, 0).attr, term::ATTR_NONE);
  EXPECT_EQ(t.cell(7, 0).attr, term::ATTR_NONE);
}

TEST(TermScreen, ForegroundLightness) {
  TermScreen t(5, 1);
  t.write("\x1b[37ma\x1b[31mb\x1b[97mc\x1b[38;2;250;250;250md\x1b[39me");
  EXPECT_EQ(t.cell(0, 0).attr, term::ATTR_FG_LIGHT);
  EXPECT_EQ(t.cell(1, 0).attr, term::ATTR_NONE);
  EXPECT_EQ(t.cell(2, 0).attr, term::ATTR_FG_LIGHT);
  EXPECT_EQ(t.cell(3, 0).attr, term::ATTR_FG_LIGHT);
  EXPECT_EQ(t.cell(4, 0).attr, term::ATTR_NONE);
}

TEST(TermScreen, EraseKeepsBackground) {
  TermScreen t(4, 1);
  t.write("\x1b[44m\x1b[K");
  EXPECT_EQ(t.cell(3, 0).attr, term::ATTR_BG);
}

TEST(TermScreen, CellLookText) {
  term::Cell plain{'a', term::ATTR_NONE};
  auto l = term::lookOf(plain, false);
  EXPECT_FALSE(l.filled);
  EXPECT_TRUE(l.glyphBlack);
  l = term::lookOf(plain, true);  // cursor
  EXPECT_TRUE(l.filled);
  EXPECT_FALSE(l.glyphBlack);
  // Coloured background: filled, text white whatever its colour.
  l = term::lookOf(term::Cell{'a', term::ATTR_BG}, false);
  EXPECT_TRUE(l.filled);
  EXPECT_FALSE(l.glyphBlack);
  l = term::lookOf(term::Cell{'a', term::ATTR_INVERSE}, false);
  EXPECT_TRUE(l.filled);
  EXPECT_FALSE(l.glyphBlack);
}

TEST(TermScreen, CellLookPowerline) {
  constexpr uint32_t kRoundRight = 0xE0B4;  // solid right half circle
  // Dark segment ending on the page: black cap, as on a colour terminal.
  auto l = term::lookOf(term::Cell{kRoundRight, term::ATTR_NONE}, false);
  EXPECT_FALSE(l.filled);
  EXPECT_TRUE(l.glyphBlack);
  EXPECT_EQ(l.ch, kRoundRight);
  // Light segment (white) ending on the page: thin outline instead of a blob.
  l = term::lookOf(term::Cell{kRoundRight, term::ATTR_FG_LIGHT}, false);
  EXPECT_FALSE(l.filled);
  EXPECT_TRUE(l.glyphBlack);
  EXPECT_EQ(l.ch, kRoundRight + 1);
  // Light segment into a dark one: white cap on black.
  l = term::lookOf(term::Cell{kRoundRight, static_cast<uint8_t>(term::ATTR_FG_LIGHT | term::ATTR_BG)}, false);
  EXPECT_TRUE(l.filled);
  EXPECT_FALSE(l.glyphBlack);
  EXPECT_EQ(l.ch, kRoundRight);
  // Two dark segments: thin white divider on black.
  l = term::lookOf(term::Cell{kRoundRight, term::ATTR_BG}, false);
  EXPECT_TRUE(l.filled);
  EXPECT_FALSE(l.glyphBlack);
  EXPECT_EQ(l.ch, kRoundRight + 1);
}

TEST(TermScreen, OscTitleIsIgnored) {
  TermScreen t(10, 1);
  t.write("\x1b]0;user@host: ~\x07$ ");
  t.write("\x1b]2;title\x1b\\x");
  EXPECT_EQ(t.rowText(0), "$ x");
}

TEST(TermScreen, CursorReportAndDeviceAttributes) {
  TermScreen t(10, 5);
  std::string replies;
  t.setReply([&](const std::string& s) { replies += s; });
  t.write("\x1b[3;4H\x1b[6n\x1b[c");
  EXPECT_EQ(replies, "\x1b[3;4R\x1b[?1;2c");
}

TEST(TermScreen, TabStops) {
  TermScreen t(20, 1);
  t.write("a\tb");
  EXPECT_EQ(t.cursorCol(), 9);
  EXPECT_EQ(t.cell(8, 0).ch, static_cast<uint32_t>('b'));
}

TEST(TermScreen, AppCursorMode) {
  TermScreen t(10, 2);
  EXPECT_FALSE(t.appCursorKeys());
  t.write("\x1b[?1h");
  EXPECT_TRUE(t.appCursorKeys());
  t.write("\x1b[?1l");
  EXPECT_FALSE(t.appCursorKeys());
}

TEST(TermScreen, DirtyRowsTrackChanges) {
  TermScreen t(10, 4);
  t.clearDirty();
  EXPECT_FALSE(t.anyDirty());
  t.write("x");
  EXPECT_TRUE(t.isRowDirty(0));
  EXPECT_FALSE(t.isRowDirty(2));
  t.clearDirty();
  t.write("\x1b[3;1H");  // cursor moved: old and new row redraw
  EXPECT_TRUE(t.isRowDirty(0));
  EXPECT_TRUE(t.isRowDirty(2));
  EXPECT_FALSE(t.isRowDirty(1));
}

TEST(TermScreen, SplitEscapeSequenceAcrossWrites) {
  TermScreen t(10, 3);
  t.write("\x1b[");
  t.write("2;");
  t.write("5Hz");
  EXPECT_EQ(t.cell(4, 1).ch, static_cast<uint32_t>('z'));
}

TEST(TermScreen, ResizeKeepsCursorLine) {
  TermScreen t(10, 4);
  t.write("1\r\n2\r\n3\r\n4");
  t.resize(8, 2);
  EXPECT_EQ(rows(t), (std::vector<std::string>{"3", "4"}));
  EXPECT_EQ(t.cursorRow(), 1);
}

TEST(TermScreen, HistoryTextAcrossScrollback) {
  TermScreen t(10, 2, 10);
  t.write("one\r\ntwo\r\nthree\r\nfour");
  ASSERT_EQ(t.scrollbackSize(), 2);
  EXPECT_EQ(t.historyLines(), 4);
  EXPECT_EQ(t.historyText(0, 0, 3, 9), "one\ntwo\nthree\nfour");
  EXPECT_EQ(t.historyText(1, 1, 2, 2), "wo\nthr");
  // Reversed ends give the same text.
  EXPECT_EQ(t.historyText(2, 2, 1, 1), "wo\nthr");
  // Trailing blanks are not copied.
  EXPECT_EQ(t.historyText(3, 0, 3, 9), "four");
}

TEST(TermScreen, ShowHistoryLineScrollsTheView) {
  TermScreen t(10, 2, 10);
  t.write("a\r\nb\r\nc\r\nd\r\ne");
  ASSERT_EQ(t.scrollbackSize(), 3);
  t.showHistoryLine(0);
  EXPECT_EQ(t.viewTopLine(), 0);
  EXPECT_EQ(t.viewCell(0, 0).ch, static_cast<uint32_t>('a'));
  t.showHistoryLine(4);
  EXPECT_EQ(t.viewOffset(), 0);
}

// Long output wraps both the scrollback ring and the ring of screen rows.
TEST(TermScreen, LongOutputKeepsTheNewestLines) {
  TermScreen t(8, 3, 5);
  std::string all;
  for (int i = 1; i <= 100; i++) all += "\r\n" + std::to_string(i);
  t.write(all);
  ASSERT_EQ(t.scrollbackSize(), 5);
  EXPECT_EQ(t.historyText(0, 0, t.historyLines() - 1, 7), "93\n94\n95\n96\n97\n98\n99\n100");
  t.scrollView(2);
  EXPECT_EQ(t.viewCell(0, 0).ch, '9');
  EXPECT_EQ(t.viewCell(1, 0).ch, '6');
}

TEST(TermScreen, ScrollRegionAfterFullScroll) {
  TermScreen t(8, 4, 5);
  t.write("1\r\n2\r\n3\r\n4\r\n5\r\n6");  // the rows are rotated now
  t.write("\x1b[2;3r\x1b[3;1H\nx");       // scroll rows 2-3 only
  EXPECT_EQ(t.rowText(0), "3");
  EXPECT_EQ(t.rowText(1), "5");
  EXPECT_EQ(t.rowText(2), "x");
  EXPECT_EQ(t.rowText(3), "6");
}

TEST(TermScreen, ResizeAfterScrollKeepsHistory) {
  TermScreen t(4, 2, 4);
  t.write("aaaa\r\nbbbb\r\ncccc\r\ndddd");
  t.resize(6, 2);
  t.write("\r\neeeeee\r\nffffff");
  EXPECT_EQ(t.historyText(0, 0, t.historyLines() - 1, 5), "aaaa\nbbbb\ncccc\ndddd\neeeeee\nffffff");
  t.resize(3, 2);
  t.write("\r\ngg");
  t.resize(6, 2);
  EXPECT_EQ(t.historyText(0, 0, 0, 5), "bbbb");
}

TEST(TermScreen, Osc52SetsClipboard) {
  TermScreen t(10, 2);
  std::string got;
  t.setClipboardHandler([&](const std::string& s) { got = s; });
  t.write("\x1b]52;c;aGVsbG8gw6l0w6k=\x07");  // "hello été"
  EXPECT_EQ(got, "hello \xC3\xA9t\xC3\xA9");
  got.clear();
  t.write("\x1b]52;c;Zm9v\x1b\\");  // ST terminator
  EXPECT_EQ(got, "foo");
  // Queries are refused and other OSCs are ignored; nothing reaches the screen.
  got = "unchanged";
  t.write("\x1b]52;c;?\x07\x1b]0;title\x07");
  EXPECT_EQ(got, "unchanged");
  EXPECT_EQ(t.rowText(0), "");
}

TEST(TermScreen, BracketedPasteMode) {
  TermScreen t(10, 2);
  EXPECT_FALSE(t.bracketedPaste());
  t.write("\x1b[?2004h");
  EXPECT_TRUE(t.bracketedPaste());
  t.write("\x1b[?2004l");
  EXPECT_FALSE(t.bracketedPaste());
}
