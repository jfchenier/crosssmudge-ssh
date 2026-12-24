#include "TermScreen.h"

#include <algorithm>
#include <cstdio>
#include <new>
#include <utility>

namespace {

// Backgrounds at least this bright (0-255 luma) are drawn as the page, so
// "black on white" highlights do not turn into solid blocks.
constexpr int kLightLuma = 200;

// xterm 256-colour index: is it white or a very light grey?
bool isLightIndex(int n) {
  if (n == 7 || n == 15) return true;         // white, bright white
  if (n >= 232 && n <= 255) return n >= 252;  // greyscale ramp
  if (n >= 16 && n <= 231) {                  // 6x6x6 cube
    static constexpr int kLevel[6] = {0, 95, 135, 175, 215, 255};
    const int c = n - 16;
    const int r = kLevel[c / 36], g = kLevel[(c / 6) % 6], b = kLevel[c % 6];
    return r * 299 + g * 587 + b * 114 >= kLightLuma * 1000;
  }
  return false;
}

}  // namespace

namespace term {

namespace {

const Cell kBlank{};

void appendUtf8(std::string& out, uint32_t cp) {
  if (cp < 0x80) {
    out += static_cast<char>(cp);
  } else if (cp < 0x800) {
    out += static_cast<char>(0xC0 | (cp >> 6));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    out += static_cast<char>(0xE0 | (cp >> 12));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else {
    out += static_cast<char>(0xF0 | (cp >> 18));
    out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  }
}

}  // namespace

CellLook lookOf(const Cell& c, bool highlight) {
  bool bgDark = (c.attr & ATTR_BG) != 0;
  bool fgDark = (c.attr & ATTR_FG_LIGHT) == 0;
  if (c.attr & ATTR_INVERSE) std::swap(bgDark, fgDark);

  CellLook look;
  look.ch = c.ch;
  look.filled = bgDark;
  look.glyphBlack = !bgDark;
  if (c.ch >= 0xE0B0 && c.ch <= 0xE0D7 && fgDark != bgDark) {
    look.glyphBlack = fgDark;
  } else if (c.ch >= 0xE0B0 && c.ch <= 0xE0BF && (c.ch & 1) == 0) {
    look.ch = c.ch + 1;  // solid separator on its own colour: thin variant
  } else if (c.ch >= 0xE0C0 && c.ch <= 0xE0D7) {
    look.ch = ' ';  // flames, pixels, ...: no outline variant, leave a gap
  }
  if (highlight) {
    look.filled = !look.filled;
    look.glyphBlack = !look.glyphBlack;
  }
  return look;
}

TermScreen::TermScreen(int cols, int rows, int scrollbackLines)
    : cols_(std::max(1, cols)), rows_(std::max(1, rows)), scrollbackMax_(std::max(0, scrollbackLines)) {
  reset();
}

void TermScreen::reset() {
  main_.cells.assign(static_cast<size_t>(cols_ * rows_), kBlank);
  alt_.cells.assign(static_cast<size_t>(cols_ * rows_), kBlank);
  main_.top = alt_.top = 0;
  altActive_ = false;
  historyStart_ = historyCount_ = 0;
  viewOffset_ = 0;
  dirty_.assign(static_cast<size_t>(rows_), true);
  curX_ = curY_ = 0;
  wrapPending_ = false;
  attr_ = ATTR_NONE;
  scrollTop_ = 0;
  scrollBottom_ = rows_ - 1;
  autoWrap_ = true;
  originMode_ = false;
  cursorVisible_ = true;
  appCursor_ = false;
  bracketedPaste_ = false;
  osc_.clear();
  oscOverflow_ = false;
  tabs_.assign(static_cast<size_t>(cols_), false);
  for (int i = 8; i < cols_; i += 8) tabs_[i] = true;
  saved_ = Saved{};
  state_ = State::Ground;
  paramCount_ = 0;
}

void TermScreen::resize(int cols, int rows) {
  cols = std::max(1, cols);
  rows = std::max(1, rows);
  if (cols == cols_ && rows == rows_) return;
  auto remap = [&](const Grid& old) {
    Grid next;
    next.cells.assign(static_cast<size_t>(cols * rows), kBlank);
    // Keep the bottom of the old screen, where the cursor usually is.
    const int shift = std::max(0, curY_ - (rows - 1));
    for (int y = 0; y < rows && y + shift < rows_; y++) {
      const Cell* from = old.cells.data() + static_cast<size_t>((old.top + y + shift) % rows_ * cols_);
      std::copy(from, from + std::min(cols, cols_), next.cells.begin() + y * cols);
    }
    return next;
  };
  main_ = remap(main_);
  alt_ = remap(alt_);
  curY_ = std::min(curY_, rows - 1);
  cols_ = cols;
  rows_ = rows;
  curX_ = std::min(curX_, cols_ - 1);
  scrollTop_ = 0;
  scrollBottom_ = rows_ - 1;
  tabs_.assign(static_cast<size_t>(cols_), false);
  for (int i = 8; i < cols_; i += 8) tabs_[i] = true;
  dirty_.assign(static_cast<size_t>(rows_), true);
  wrapPending_ = false;
}

const Cell& TermScreen::viewCell(int col, int row) const {
  if (viewOffset_ == 0) return cell(col, row);
  const int line = historyCount_ - viewOffset_ + row;
  if (line < historyCount_) return col < historyCols_ ? historyRow(line)[col] : kBlank;
  return cell(col, line - historyCount_);
}

const Cell& TermScreen::historyCell(int col, int line) const {
  const int sb = historyCount_;
  if (line < 0 || col < 0) return kBlank;
  if (line < sb) return col < historyCols_ ? historyRow(line)[col] : kBlank;
  if (line - sb >= rows_ || col >= cols_) return kBlank;
  return cell(col, line - sb);
}

std::string TermScreen::historyText(int line0, int col0, int line1, int col1) const {
  if (line1 < line0 || (line1 == line0 && col1 < col0)) {
    std::swap(line0, line1);
    std::swap(col0, col1);
  }
  line0 = std::max(0, line0);
  line1 = std::min(historyLines() - 1, line1);
  std::string out;
  for (int line = line0; line <= line1; line++) {
    const int from = line == line0 ? std::max(0, col0) : 0;
    int to = line == line1 ? std::min(cols_ - 1, col1) : cols_ - 1;
    // Drop trailing blanks; a selection inside them copies nothing there.
    int last = cols_ - 1;
    while (last >= 0 && historyCell(last, line).ch == ' ') last--;
    to = std::min(to, last);
    for (int x = from; x <= to; x++) appendUtf8(out, historyCell(x, line).ch);
    if (line != line1) out += '\n';
  }
  return out;
}

void TermScreen::showHistoryLine(int line) {
  const int top = viewTopLine();
  if (line < top) {
    scrollView(top - line);
  } else if (line >= top + rows_) {
    scrollView(-(line - (top + rows_ - 1)));
  }
}

std::string TermScreen::rowText(int row) const {
  std::string out;
  int last = cols_ - 1;
  while (last >= 0 && cell(last, row).ch == ' ') last--;
  for (int x = 0; x <= last; x++) appendUtf8(out, cell(x, row).ch);
  return out;
}

void TermScreen::scrollView(int lines) {
  const int next = std::clamp(viewOffset_ + lines, 0, historyCount_);
  if (next != viewOffset_) {
    viewOffset_ = next;
    markAllDirty();
  }
}

void TermScreen::resetView() { scrollView(-viewOffset_); }

bool TermScreen::anyDirty() const { return std::find(dirty_.begin(), dirty_.end(), true) != dirty_.end(); }

void TermScreen::clearDirty() { std::fill(dirty_.begin(), dirty_.end(), false); }

void TermScreen::markDirty(int row) {
  if (row >= 0 && row < rows_) dirty_[static_cast<size_t>(row)] = true;
}

void TermScreen::markAllDirty() { std::fill(dirty_.begin(), dirty_.end(), true); }

void TermScreen::clampCursor() {
  curX_ = std::clamp(curX_, 0, cols_ - 1);
  curY_ = std::clamp(curY_, 0, rows_ - 1);
}

void TermScreen::clearRange(int from, int to) {
  from = std::max(0, from);
  to = std::min(to, cols_ * rows_);
  if (from >= to) return;
  const Cell blank{' ', static_cast<uint8_t>(attr_ & (ATTR_INVERSE | ATTR_BG))};
  for (int r = from / cols_; r * cols_ < to; r++) {
    Cell* row = rowCells(r);
    std::fill(row + std::max(0, from - r * cols_), row + std::min(cols_, to - r * cols_), blank);
    markDirty(r);
  }
}

void TermScreen::pushHistory(const Cell* row) {
  if (scrollbackMax_ <= 0) return;
  if (!history_ || historyCols_ < cols_) {
    // First line, or the screen got wider: older lines keep their full width.
    std::unique_ptr<Cell[]> next(new (std::nothrow) Cell[static_cast<size_t>(scrollbackMax_ * cols_)]);
    if (next) {
      for (int i = 0; i < historyCount_; i++) {
        const Cell* from = historyRow(i);
        std::copy(from, from + historyCols_, next.get() + i * cols_);
      }
      history_ = std::move(next);
      historyCols_ = cols_;
      historyStart_ = 0;
    } else if (!history_) {
      return;  // no memory: the terminal works without scrollback
    }
  }
  const int slot = (historyStart_ + historyCount_) % scrollbackMax_;
  Cell* to = history_.get() + slot * historyCols_;
  const int n = std::min(cols_, historyCols_);
  std::copy(row, row + n, to);
  std::fill(to + n, to + historyCols_, kBlank);
  if (historyCount_ < scrollbackMax_) {
    historyCount_++;
  } else {
    historyStart_ = (historyStart_ + 1) % scrollbackMax_;
  }
  // Keep a scrolled-back view pinned to the same history lines.
  if (viewOffset_ > 0) viewOffset_ = std::min(viewOffset_ + 1, historyCount_);
}

void TermScreen::scrollUp(int top, int bottom, int n, bool keepHistory) {
  n = std::min(n, bottom - top + 1);
  if (keepHistory && !altActive_ && top == 0) {
    for (int i = 0; i < n; i++) pushHistory(rowCells(i));
  }
  if (top == 0 && bottom == rows_ - 1) {
    Grid& g = screen();
    g.top = (g.top + n) % rows_;
  } else {
    for (int r = top; r + n <= bottom; r++) std::copy(rowCells(r + n), rowCells(r + n) + cols_, rowCells(r));
  }
  for (int r = bottom + 1 - n; r <= bottom; r++) std::fill(rowCells(r), rowCells(r) + cols_, kBlank);
  for (int r = top; r <= bottom; r++) markDirty(r);
}

void TermScreen::scrollDown(int top, int bottom, int n) {
  n = std::min(n, bottom - top + 1);
  for (int r = bottom; r - n >= top; r--) std::copy(rowCells(r - n), rowCells(r - n) + cols_, rowCells(r));
  for (int r = top; r < top + n; r++) std::fill(rowCells(r), rowCells(r) + cols_, kBlank);
  for (int r = top; r <= bottom; r++) markDirty(r);
}

void TermScreen::lineFeed() {
  wrapPending_ = false;
  if (curY_ == scrollBottom_) {
    scrollUp(scrollTop_, scrollBottom_, 1, true);
  } else if (curY_ < rows_ - 1) {
    curY_++;
  }
}

void TermScreen::reverseIndex() {
  wrapPending_ = false;
  if (curY_ == scrollTop_) {
    scrollDown(scrollTop_, scrollBottom_, 1);
  } else if (curY_ > 0) {
    curY_--;
  }
}

void TermScreen::putChar(uint32_t cp) {
  if (wrapPending_ && autoWrap_) {
    curX_ = 0;
    lineFeed();
  }
  wrapPending_ = false;
  rowCells(curY_)[curX_] = Cell{cp, attr_};
  markDirty(curY_);
  if (curX_ == cols_ - 1) {
    if (autoWrap_) wrapPending_ = true;
  } else {
    curX_++;
  }
}

int TermScreen::param(int i, int def) const {
  if (i >= paramCount_ || params_[i] == 0) return def;
  return params_[i];
}

void TermScreen::saveCursor() { saved_ = Saved{curX_, curY_, attr_, originMode_}; }

void TermScreen::restoreCursor() {
  curX_ = saved_.x;
  curY_ = saved_.y;
  attr_ = saved_.attr;
  originMode_ = saved_.originMode;
  wrapPending_ = false;
  clampCursor();
}

void TermScreen::setAltScreen(bool on) {
  if (on == altActive_) return;
  altActive_ = on;
  if (on) std::fill(alt_.cells.begin(), alt_.cells.end(), kBlank);
  viewOffset_ = 0;
  markAllDirty();
}

void TermScreen::setFlag(uint8_t flag, bool on) {
  if (on) {
    attr_ |= flag;
  } else {
    attr_ &= static_cast<uint8_t>(~flag);
  }
}

bool TermScreen::extendedColourIsLight(int& i) const {
  // "38;5;n" / "48;5;n" (256 colours) or "38;2;r;g;b" / "48;2;r;g;b".
  if (i + 2 < paramCount_ && params_[i + 1] == 5) {
    i += 2;
    return isLightIndex(params_[i]);
  }
  if (i + 4 < paramCount_ && params_[i + 1] == 2) {
    const int luma = params_[i + 2] * 299 + params_[i + 3] * 587 + params_[i + 4] * 114;  // Rec. 601, per mille
    i += 4;
    return luma >= kLightLuma * 1000;
  }
  i = paramCount_;  // malformed: ignore the rest
  return false;
}

void TermScreen::handleSgr() {
  if (paramCount_ == 0) {
    attr_ = ATTR_NONE;
    return;
  }
  for (int i = 0; i < paramCount_; i++) {
    const int p = params_[i];
    if ((p >= 30 && p <= 37) || (p >= 90 && p <= 97)) {
      setFlag(ATTR_FG_LIGHT, isLightIndex(p >= 90 ? p - 90 + 8 : p - 30));
      continue;
    }
    if ((p >= 40 && p <= 47) || (p >= 100 && p <= 107)) {
      setFlag(ATTR_BG, !isLightIndex(p >= 100 ? p - 100 + 8 : p - 40));
      continue;
    }
    switch (p) {
      case 0:
        attr_ = ATTR_NONE;
        break;
      case 1:
        attr_ |= ATTR_BOLD;
        break;
      case 4:
        attr_ |= ATTR_UNDERLINE;
        break;
      case 7:
        attr_ |= ATTR_INVERSE;
        break;
      case 22:
        attr_ &= static_cast<uint8_t>(~ATTR_BOLD);
        break;
      case 24:
        attr_ &= static_cast<uint8_t>(~ATTR_UNDERLINE);
        break;
      case 27:
        attr_ &= static_cast<uint8_t>(~ATTR_INVERSE);
        break;
      case 38:
        setFlag(ATTR_FG_LIGHT, extendedColourIsLight(i));
        break;
      case 39:
        setFlag(ATTR_FG_LIGHT, false);
        break;
      case 48:
        setFlag(ATTR_BG, !extendedColourIsLight(i));
        break;
      case 49:
        setFlag(ATTR_BG, false);
        break;
      default:
        break;
    }
  }
}

void TermScreen::handleMode(bool set) {
  for (int i = 0; i < std::max(1, paramCount_); i++) {
    const int p = params_[i];
    if (!privateMarker_) continue;  // ANSI modes (insert, LNM) are not supported
    switch (p) {
      case 1:
        appCursor_ = set;
        break;
      case 6:
        originMode_ = set;
        curX_ = 0;
        curY_ = set ? scrollTop_ : 0;
        break;
      case 7:
        autoWrap_ = set;
        break;
      case 25:
        cursorVisible_ = set;
        markDirty(curY_);
        break;
      case 47:
      case 1047:
        setAltScreen(set);
        break;
      case 2004:
        bracketedPaste_ = set;
        break;
      case 1049:
        if (set) {
          saveCursor();
          setAltScreen(true);
        } else {
          setAltScreen(false);
          restoreCursor();
        }
        break;
      default:
        break;
    }
  }
}

void TermScreen::handleCsi(uint8_t final) {
  if (otherMarker_ && final != 'c') return;
  const int top = originMode_ ? scrollTop_ : 0;
  const int bottom = originMode_ ? scrollBottom_ : rows_ - 1;
  switch (final) {
    case 'A':
      curY_ = std::max(curY_ >= scrollTop_ ? scrollTop_ : 0, curY_ - param(0, 1));
      break;
    case 'B':
      curY_ = std::min(curY_ <= scrollBottom_ ? scrollBottom_ : rows_ - 1, curY_ + param(0, 1));
      break;
    case 'C':
      curX_ = std::min(cols_ - 1, curX_ + param(0, 1));
      break;
    case 'D':
      curX_ = std::max(0, curX_ - param(0, 1));
      break;
    case 'E':
      curX_ = 0;
      curY_ = std::min(rows_ - 1, curY_ + param(0, 1));
      break;
    case 'F':
      curX_ = 0;
      curY_ = std::max(0, curY_ - param(0, 1));
      break;
    case 'G':
    case '`':
      curX_ = std::clamp(param(0, 1) - 1, 0, cols_ - 1);
      break;
    case 'd':
      curY_ = std::clamp(top + param(0, 1) - 1, top, bottom);
      break;
    case 'H':
    case 'f':
      curY_ = std::clamp(top + param(0, 1) - 1, top, bottom);
      curX_ = std::clamp(param(1, 1) - 1, 0, cols_ - 1);
      break;
    case 'J': {
      const int mode = param(0, 0);
      const int here = curY_ * cols_ + curX_;
      if (mode == 0) clearRange(here, cols_ * rows_);
      if (mode == 1) clearRange(0, here + 1);
      if (mode == 2 || mode == 3) clearRange(0, cols_ * rows_);
      break;
    }
    case 'K': {
      const int mode = param(0, 0);
      const int rowStart = curY_ * cols_;
      if (mode == 0) clearRange(rowStart + curX_, rowStart + cols_);
      if (mode == 1) clearRange(rowStart, rowStart + curX_ + 1);
      if (mode == 2) clearRange(rowStart, rowStart + cols_);
      break;
    }
    case 'L':
      if (curY_ >= scrollTop_ && curY_ <= scrollBottom_) scrollDown(curY_, scrollBottom_, param(0, 1));
      curX_ = 0;
      break;
    case 'M':
      if (curY_ >= scrollTop_ && curY_ <= scrollBottom_) {
        // Deleting lines inside a region must not feed scrollback.
        scrollUp(curY_, scrollBottom_, param(0, 1), false);
      }
      curX_ = 0;
      break;
    case 'S':
      scrollUp(scrollTop_, scrollBottom_, param(0, 1), false);
      break;
    case 'T':
      scrollDown(scrollTop_, scrollBottom_, param(0, 1));
      break;
    case 'P': {
      const int n = std::min(param(0, 1), cols_ - curX_);
      Cell* rowBegin = rowCells(curY_);
      std::move(rowBegin + curX_ + n, rowBegin + cols_, rowBegin + curX_);
      std::fill(rowBegin + cols_ - n, rowBegin + cols_, kBlank);
      markDirty(curY_);
      break;
    }
    case '@': {
      const int n = std::min(param(0, 1), cols_ - curX_);
      Cell* rowBegin = rowCells(curY_);
      std::move_backward(rowBegin + curX_, rowBegin + cols_ - n, rowBegin + cols_);
      std::fill(rowBegin + curX_, rowBegin + curX_ + n, kBlank);
      markDirty(curY_);
      break;
    }
    case 'X': {
      const int rowStart = curY_ * cols_;
      clearRange(rowStart + curX_, rowStart + std::min(cols_, curX_ + param(0, 1)));
      break;
    }
    case 'm':
      handleSgr();
      break;
    case 'r': {
      const int t = param(0, 1) - 1;
      const int b = param(1, rows_) - 1;
      if (t < b && b < rows_) {
        scrollTop_ = t;
        scrollBottom_ = b;
        curX_ = 0;
        curY_ = originMode_ ? scrollTop_ : 0;
      }
      break;
    }
    case 's':
      saveCursor();
      break;
    case 'u':
      restoreCursor();
      break;
    case 'h':
      handleMode(true);
      break;
    case 'l':
      handleMode(false);
      break;
    case 'g':
      if (param(0, 0) == 3) std::fill(tabs_.begin(), tabs_.end(), false);
      if (param(0, 0) == 0) tabs_[static_cast<size_t>(curX_)] = false;
      break;
    case 'n':
      if (reply_ && param(0, 0) == 6) {
        char buf[24];
        std::snprintf(buf, sizeof(buf), "\x1b[%d;%dR", curY_ + 1 - (originMode_ ? scrollTop_ : 0), curX_ + 1);
        reply_(buf);
      } else if (reply_ && param(0, 0) == 5) {
        reply_("\x1b[0n");
      }
      break;
    case 'c':
      if (reply_ && param(0, 0) == 0) reply_(otherMarker_ ? "\x1b[>0;0;0c" : "\x1b[?1;2c");
      break;
    default:
      break;
  }
  if (final != 'm' && final != 'n' && final != 'c' && final != 'h' && final != 'l') wrapPending_ = false;
  clampCursor();
}

namespace {

int base64Value(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+') return 62;
  if (c == '/') return 63;
  return -1;
}

bool decodeBase64(const std::string& in, size_t from, std::string& out) {
  uint32_t acc = 0;
  int bits = 0;
  for (size_t i = from; i < in.size(); i++) {
    const char c = in[i];
    if (c == '=') break;
    const int v = base64Value(c);
    if (v < 0) return false;
    acc = (acc << 6) | static_cast<uint32_t>(v);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out += static_cast<char>((acc >> bits) & 0xFF);
    }
  }
  return true;
}

}  // namespace

void TermScreen::handleOsc() {
  // OSC 52 ; <selection> ; <base64 text>. A "?" asks the terminal to send
  // its clipboard back: refused, so a remote program can't read it.
  if (!clipboard_ || oscOverflow_ || osc_.compare(0, 3, "52;") != 0) return;
  const size_t semi = osc_.find(';', 3);
  if (semi == std::string::npos) return;
  if (osc_.compare(semi + 1, std::string::npos, "?") == 0) return;
  std::string text;
  if (decodeBase64(osc_, semi + 1, text)) clipboard_(text);
}

void TermScreen::handleEsc(uint8_t b) {
  state_ = State::Ground;
  switch (b) {
    case '[':
      state_ = State::Csi;
      paramCount_ = 0;
      for (int& p : params_) p = 0;
      privateMarker_ = false;
      otherMarker_ = false;
      break;
    case ']':
      state_ = State::Osc;
      osc_.clear();
      oscOverflow_ = false;
      break;
    case '(':
    case ')':
    case '*':
    case '+':
      state_ = State::Charset;
      break;
    case '7':
      saveCursor();
      break;
    case '8':
      restoreCursor();
      break;
    case 'D':
      lineFeed();
      break;
    case 'E':
      curX_ = 0;
      lineFeed();
      break;
    case 'M':
      reverseIndex();
      break;
    case 'H':
      tabs_[static_cast<size_t>(curX_)] = true;
      break;
    case 'c':
      reset();
      break;
    default:
      break;  // ESC = / ESC > keypad modes and others are ignored
  }
}

void TermScreen::write(const uint8_t* data, size_t len) {
  const int startRow = curY_;
  for (size_t i = 0; i < len; i++) {
    const uint8_t b = data[i];

    // C0 controls act in any state except inside strings.
    if (state_ != State::Osc && state_ != State::OscEsc && b < 0x20 && b != 0x1B) {
      switch (b) {
        case '\r':
          curX_ = 0;
          wrapPending_ = false;
          break;
        case '\n':
        case 0x0B:
        case 0x0C:
          lineFeed();
          break;
        case 0x08:
          if (curX_ > 0) curX_--;
          wrapPending_ = false;
          break;
        case '\t': {
          int x = curX_ + 1;
          while (x < cols_ - 1 && !tabs_[static_cast<size_t>(x)]) x++;
          curX_ = std::min(x, cols_ - 1);
          wrapPending_ = false;
          break;
        }
        case 0x18:
        case 0x1A:
          state_ = State::Ground;
          break;  // CAN/SUB abort a sequence
        default:
          break;  // BEL, SO/SI and the rest
      }
      continue;
    }

    switch (state_) {
      case State::Ground:
        if (b == 0x1B) {
          state_ = State::Esc;
        } else if (b < 0x80) {
          if (b != 0x7F) putChar(b);
        } else if ((b & 0xE0) == 0xC0) {
          utf8Cp_ = b & 0x1F;
          utf8Remaining_ = 1;
          state_ = State::Utf8;
        } else if ((b & 0xF0) == 0xE0) {
          utf8Cp_ = b & 0x0F;
          utf8Remaining_ = 2;
          state_ = State::Utf8;
        } else if ((b & 0xF8) == 0xF0) {
          utf8Cp_ = b & 0x07;
          utf8Remaining_ = 3;
          state_ = State::Utf8;
        } else {
          putChar(0xFFFD);
        }
        break;

      case State::Utf8:
        if ((b & 0xC0) != 0x80) {
          state_ = State::Ground;
          putChar(0xFFFD);
          i--;  // reprocess this byte in Ground
          break;
        }
        utf8Cp_ = (utf8Cp_ << 6) | (b & 0x3F);
        if (--utf8Remaining_ == 0) {
          state_ = State::Ground;
          putChar(utf8Cp_);
        }
        break;

      case State::Esc:
        handleEsc(b);
        break;

      case State::Csi:
        if (b >= '0' && b <= '9') {
          if (paramCount_ == 0) paramCount_ = 1;
          int& p = params_[paramCount_ - 1];
          if (p < 10000) p = p * 10 + (b - '0');
        } else if (b == ';' || b == ':') {
          if (paramCount_ == 0) paramCount_ = 1;
          if (paramCount_ < kMaxParams) paramCount_++;
        } else if (b == '?') {
          privateMarker_ = true;
        } else if (b == '>' || b == '=' || b == '<') {
          otherMarker_ = true;
        } else if (b >= 0x20 && b <= 0x2F) {
          // intermediate bytes (e.g. "CSI ! p"): accepted and ignored
        } else if (b >= 0x40 && b <= 0x7E) {
          state_ = State::Ground;
          handleCsi(b);
        } else if (b == 0x1B) {
          state_ = State::Esc;
        } else {
          state_ = State::Ground;
        }
        break;

      case State::Osc:
        // Collected up to BEL or ESC \. Only OSC 52 (clipboard) is used;
        // window titles and the like are dropped.
        if (b == 0x07) {
          state_ = State::Ground;
          handleOsc();
        } else if (b == 0x1B) {
          state_ = State::OscEsc;
        } else if (osc_.size() < kMaxOscBytes) {
          osc_ += static_cast<char>(b);
        } else {
          oscOverflow_ = true;
        }
        break;

      case State::OscEsc:
        if (b == '\\') {
          state_ = State::Ground;
          handleOsc();
        } else {
          state_ = State::Osc;
        }
        break;

      case State::Charset:
        state_ = State::Ground;
        break;
    }
  }
  // The renderer draws the cursor, so both its old and new rows need a redraw.
  if (curY_ != startRow) markDirty(startRow);
  markDirty(curY_);
}

}  // namespace term
