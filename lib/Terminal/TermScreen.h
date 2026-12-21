#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// A small VT100/xterm-subset terminal: the screen model and the escape
// sequence parser in one class. It covers what a shell, less, top-style
// redraws and line editors (readline, zsh) send, and ignores colours. Pure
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
};

struct Cell {
  uint32_t ch = ' ';
  uint8_t attr = ATTR_NONE;
  bool operator==(const Cell& o) const { return ch == o.ch && attr == o.attr; }
};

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
  const Cell& cell(int col, int row) const { return screen()[row * cols_ + col]; }
  const Cell& viewCell(int col, int row) const;
  std::string rowText(int row) const;  // live screen, UTF-8, right-trimmed

  // History addressing for copy mode: lines 0..scrollbackSize()-1 are the
  // scrollback (oldest first), then the live screen rows.
  int historyLines() const { return static_cast<int>(scrollback_.size()) + rows_; }
  int viewTopLine() const { return static_cast<int>(scrollback_.size()) - viewOffset_; }
  const Cell& historyCell(int col, int line) const;
  // Text between two positions, inclusive, in reading order. Trailing spaces
  // are dropped from each line and lines are joined with '\n'.
  std::string historyText(int line0, int col0, int line1, int col1) const;
  // Scroll the view so that a history line is on screen.
  void showHistoryLine(int line);

  int scrollbackSize() const { return static_cast<int>(scrollback_.size()); }
  int viewOffset() const { return viewOffset_; }
  void scrollView(int lines);  // positive = back in history
  void resetView();

  // Dirty rows since the last clearDirty(); a scroll marks every row.
  bool isRowDirty(int row) const { return dirty_[row]; }
  bool anyDirty() const;
  void clearDirty();

 private:
  enum class State : uint8_t { Ground, Esc, Csi, Osc, OscEsc, Charset, Utf8 };

  std::vector<Cell>& screen() { return altActive_ ? alt_ : main_; }
  const std::vector<Cell>& screen() const { return altActive_ ? alt_ : main_; }

  void putChar(uint32_t cp);
  void lineFeed();
  void reverseIndex();
  void scrollUp(int top, int bottom, int n);
  void scrollDown(int top, int bottom, int n);
  void clearRange(int fromIndex, int toIndex);  // [from, to) on the live screen
  void markDirty(int row);
  void markAllDirty();
  void clampCursor();
  void handleCsi(uint8_t final);
  void handleSgr();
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
  std::vector<Cell> main_;
  std::vector<Cell> alt_;
  bool altActive_ = false;
  std::vector<std::vector<Cell>> scrollback_;  // oldest first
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
