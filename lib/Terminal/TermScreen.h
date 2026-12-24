#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// A small VT100/xterm-subset terminal: the screen model and the escape
// sequence parser in one class. It covers what a shell, less, top-style
// redraws and line editors (readline, zsh) send. Colours become one bit
// each: white and very light colours are "light" (the page), everything else
// is "dark" (ink). Pure
// C++ with no device dependencies, so it is unit tested on the host.
//
// The renderer reads cells and asks which rows changed since it last drew,
// so the e-ink screen only refreshes those lines.
namespace term {

enum Attr : uint8_t {
  ATTR_NONE = 0,
  ATTR_BOLD = 1 << 0,
  ATTR_INVERSE = 1 << 1,
  ATTR_UNDERLINE = 1 << 2,
  // A dark background colour: the cell is drawn filled, like inverse, so
  // Powerline prompt segments and status bars keep their shape.
  ATTR_BG = 1 << 3,
  // A light foreground colour (white, light grey). Text stays readable
  // whatever its colour; this only decides how Powerline separators, which
  // are drawn in the colour of the segment they close, are inked.
  ATTR_FG_LIGHT = 1 << 4,
};

struct Cell {
  uint32_t ch = ' ';
  uint8_t attr = ATTR_NONE;
  bool operator==(const Cell& o) const { return ch == o.ch && attr == o.attr; }
};

// How to draw one cell on a 1-bit screen.
struct CellLook {
  bool filled = false;     // paint the cell black
  bool glyphBlack = true;  // ink for the character
  uint32_t ch = ' ';       // character to draw (Powerline separators may change)
};

// Inverse, background colour and highlight (cursor, selection) decide the
// fill; text always contrasts with it. Powerline separators (U+E0B0..E0D7)
// are drawn in their own colour's ink, as on a colour terminal, so a dark
// segment gets its rounded or pointed ends. Where the separator would vanish
// (same ink as the cell), the thin outline variant is drawn instead, which is
// what prompts use between segments of the same colour.
CellLook lookOf(const Cell& c, bool highlight);

class TermScreen {
 public:
  // Bytes the terminal must send back to the host (cursor position and
  // device attribute reports).
  using ReplyFn = std::function<void(const std::string&)>;
  // Text a program on the host copied with OSC 52 (tmux, vim, printf).
  using ClipboardFn = std::function<void(const std::string&)>;
  static constexpr size_t kMaxOscBytes = 16384;

  TermScreen(int cols, int rows, int scrollbackLines = 200);

  void setReply(ReplyFn reply) { reply_ = std::move(reply); }
  void setClipboardHandler(ClipboardFn fn) { clipboard_ = std::move(fn); }
  void write(const uint8_t* data, size_t len);
  void write(const std::string& s) { write(reinterpret_cast<const uint8_t*>(s.data()), s.size()); }
  void resize(int cols, int rows);
  void reset();

  int cols() const { return cols_; }
  int rows() const { return rows_; }
  int cursorCol() const { return curX_; }
  int cursorRow() const { return curY_; }
  bool cursorVisible() const { return cursorVisible_; }
  bool appCursorKeys() const { return appCursor_; }
  bool bracketedPaste() const { return bracketedPaste_; }

  // Row 0 is the top of the live screen. With a scroll offset > 0 the view
  // shows scrollback instead; viewCell() reads through it.
  const Cell& cell(int col, int row) const { return rowCells(row)[col]; }
  const Cell& viewCell(int col, int row) const;
  std::string rowText(int row) const;  // live screen, UTF-8, right-trimmed

  // History addressing for copy mode: lines 0..scrollbackSize()-1 are the
  // scrollback (oldest first), then the live screen rows.
  int historyLines() const { return historyCount_ + rows_; }
  int viewTopLine() const { return historyCount_ - viewOffset_; }
  const Cell& historyCell(int col, int line) const;
  // Text between two positions, inclusive, in reading order. Trailing spaces
  // are dropped from each line and lines are joined with '\n'.
  std::string historyText(int line0, int col0, int line1, int col1) const;
  // Scroll the view so that a history line is on screen.
  void showHistoryLine(int line);

  int scrollbackSize() const { return historyCount_; }
  int viewOffset() const { return viewOffset_; }
  void scrollView(int lines);  // positive = back in history
  void resetView();

  // Dirty rows since the last clearDirty(); a scroll marks every row.
  bool isRowDirty(int row) const { return dirty_[row]; }
  bool anyDirty() const;
  void clearDirty();

 private:
  enum class State : uint8_t { Ground, Esc, Csi, Osc, OscEsc, Charset, Utf8 };

  // The cells of one screen. Rows are a ring starting at top, so scrolling the
  // whole screen moves no cells.
  struct Grid {
    std::vector<Cell> cells;
    int top = 0;
  };
  Grid& screen() { return altActive_ ? alt_ : main_; }
  const Grid& screen() const { return altActive_ ? alt_ : main_; }
  const Cell* rowCells(int row) const {
    const Grid& g = screen();
    const int r = g.top + row;
    return g.cells.data() + static_cast<size_t>(r < rows_ ? r : r - rows_) * static_cast<size_t>(cols_);
  }
  Cell* rowCells(int row) { return const_cast<Cell*>(static_cast<const TermScreen*>(this)->rowCells(row)); }

  void pushHistory(const Cell* row);
  // One scrollback line (0 = oldest); historyCols_ cells.
  const Cell* historyRow(int line) const {
    return history_.get() +
           static_cast<size_t>((historyStart_ + line) % scrollbackMax_) * static_cast<size_t>(historyCols_);
  }

  void putChar(uint32_t cp);
  void lineFeed();
  void reverseIndex();
  void scrollUp(int top, int bottom, int n, bool keepHistory);
  void scrollDown(int top, int bottom, int n);
  void clearRange(int fromIndex, int toIndex);  // [from, to) on the live screen
  void markDirty(int row);
  void markAllDirty();
  void clampCursor();
  void handleCsi(uint8_t final);
  void handleSgr();
  void setFlag(uint8_t flag, bool on);
  bool extendedColourIsLight(int& i) const;  // advances i past the colour
  void handleMode(bool set);
  void handleEsc(uint8_t b);
  int param(int i, int def) const;
  void saveCursor();
  void restoreCursor();
  void setAltScreen(bool on);
  void handleOsc();

  int cols_;
  int rows_;
  int scrollbackMax_;
  Grid main_;
  Grid alt_;
  bool altActive_ = false;
  // Scrollback: a ring of scrollbackMax_ lines in one allocation, made at the
  // first scroll. One block per line would land in internal RAM on the reader
  // and leave none for Wi-Fi; one big block goes to PSRAM.
  std::unique_ptr<Cell[]> history_;
  int historyCols_ = 0;
  int historyStart_ = 0;
  int historyCount_ = 0;
  int viewOffset_ = 0;
  std::vector<bool> dirty_;

  int curX_ = 0;
  int curY_ = 0;
  bool wrapPending_ = false;
  uint8_t attr_ = ATTR_NONE;
  int scrollTop_ = 0;
  int scrollBottom_ = 0;  // inclusive
  bool autoWrap_ = true;
  bool originMode_ = false;
  bool cursorVisible_ = true;
  bool appCursor_ = false;
  bool bracketedPaste_ = false;
  std::vector<bool> tabs_;

  struct Saved {
    int x = 0, y = 0;
    uint8_t attr = ATTR_NONE;
    bool originMode = false;
  } saved_;

  State state_ = State::Ground;
  static constexpr int kMaxParams = 16;
  int params_[kMaxParams] = {};
  int paramCount_ = 0;
  bool privateMarker_ = false;  // '?' in CSI
  bool otherMarker_ = false;    // '>' or '=' in CSI
  uint32_t utf8Cp_ = 0;
  uint8_t utf8Remaining_ = 0;

  std::string osc_;
  bool oscOverflow_ = false;

  ReplyFn reply_;
  ClipboardFn clipboard_;
};

}  // namespace term
