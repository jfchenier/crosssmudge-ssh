#include "SerialKeyDecoder.h"

namespace keyinput {

const char* keyName(Key key) {
  switch (key) {
    case Key::Char:
      return "char";
    case Key::Enter:
      return "enter";
    case Key::Backspace:
      return "backspace";
    case Key::Tab:
      return "tab";
    case Key::Escape:
      return "escape";
    case Key::Up:
      return "up";
    case Key::Down:
      return "down";
    case Key::Left:
      return "left";
    case Key::Right:
      return "right";
    case Key::Home:
      return "home";
    case Key::End:
      return "end";
    case Key::PageUp:
      return "page_up";
    case Key::PageDown:
      return "page_down";
    case Key::Insert:
      return "insert";
    case Key::Delete:
      return "delete";
    case Key::F1:
      return "f1";
    case Key::F2:
      return "f2";
    case Key::F3:
      return "f3";
    case Key::F4:
      return "f4";
    case Key::F5:
      return "f5";
    case Key::F6:
      return "f6";
    case Key::F7:
      return "f7";
    case Key::F8:
      return "f8";
    case Key::F9:
      return "f9";
    case Key::F10:
      return "f10";
    case Key::F11:
      return "f11";
    case Key::F12:
      return "f12";
    case Key::None:
      break;
  }
  return "none";
}

int encodeUtf8(uint32_t cp, char* out) {
  if (cp < 0x80) {
    out[0] = static_cast<char>(cp);
    out[1] = 0;
    return 1;
  }
  if (cp < 0x800) {
    out[0] = static_cast<char>(0xC0 | (cp >> 6));
    out[1] = static_cast<char>(0x80 | (cp & 0x3F));
    out[2] = 0;
    return 2;
  }
  if (cp < 0x10000) {
    out[0] = static_cast<char>(0xE0 | (cp >> 12));
    out[1] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out[2] = static_cast<char>(0x80 | (cp & 0x3F));
    out[3] = 0;
    return 3;
  }
  out[0] = static_cast<char>(0xF0 | (cp >> 18));
  out[1] = static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
  out[2] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
  out[3] = static_cast<char>(0x80 | (cp & 0x3F));
  out[4] = 0;
  return 4;
}

namespace {

// xterm encodes modifiers as 1 + (shift | alt<<1 | ctrl<<2), which matches
// our bit layout.
uint8_t xtermMods(int param) {
  if (param < 2) return MOD_NONE;
  return static_cast<uint8_t>((param - 1) & (MOD_SHIFT | MOD_ALT | MOD_CTRL));
}

Key tildeKey(int code) {
  switch (code) {
    case 1:
    case 7:
      return Key::Home;
    case 2:
      return Key::Insert;
    case 3:
      return Key::Delete;
    case 4:
    case 8:
      return Key::End;
    case 5:
      return Key::PageUp;
    case 6:
      return Key::PageDown;
    case 11:
      return Key::F1;
    case 12:
      return Key::F2;
    case 13:
      return Key::F3;
    case 14:
      return Key::F4;
    case 15:
      return Key::F5;
    case 17:
      return Key::F6;
    case 18:
      return Key::F7;
    case 19:
      return Key::F8;
    case 20:
      return Key::F9;
    case 21:
      return Key::F10;
    case 23:
      return Key::F11;
    case 24:
      return Key::F12;
    default:
      return Key::None;
  }
}

Key letterKey(uint8_t final) {
  switch (final) {
    case 'A':
      return Key::Up;
    case 'B':
      return Key::Down;
    case 'C':
      return Key::Right;
    case 'D':
      return Key::Left;
    case 'H':
      return Key::Home;
    case 'F':
      return Key::End;
    case 'P':
      return Key::F1;
    case 'Q':
      return Key::F2;
    case 'R':
      return Key::F3;
    case 'S':
      return Key::F4;
    default:
      return Key::None;
  }
}

}  // namespace

void SerialKeyDecoder::emit(Key key, uint8_t mods, uint32_t cp) {
  if (!sink_ || key == Key::None) return;
  KeyEvent ev;
  ev.key = key;
  ev.modifiers = mods;
  ev.codepoint = cp;
  sink_(ev, ctx_);
}

void SerialKeyDecoder::reset() {
  state_ = State::Ground;
  paramCount_ = 0;
  utf8Remaining_ = 0;
  utf8Mods_ = MOD_NONE;
  lastWasCr_ = false;
}

void SerialKeyDecoder::flush(uint32_t nowMs) {
  if (state_ == State::Esc && nowMs - escStartMs_ >= kEscTimeoutMs) {
    state_ = State::Ground;
    emit(Key::Escape);
  }
}

void SerialKeyDecoder::handleGround(uint8_t b) {
  const bool wasCr = lastWasCr_;
  lastWasCr_ = false;

  switch (b) {
    case 0x1B:
      state_ = State::Esc;
      return;
    case '\r':
      lastWasCr_ = true;
      emit(Key::Enter, utf8Mods_);
      utf8Mods_ = MOD_NONE;
      return;
    case '\n':
      if (!wasCr) emit(Key::Enter, utf8Mods_);
      utf8Mods_ = MOD_NONE;
      return;
    case '\t':
      emit(Key::Tab, utf8Mods_);
      utf8Mods_ = MOD_NONE;
      return;
    case 0x08:
    case 0x7F:
      emit(Key::Backspace, utf8Mods_);
      utf8Mods_ = MOD_NONE;
      return;
    default:
      break;
  }

  if (b == 0x00) {  // Ctrl+Space / Ctrl+@
    emit(Key::Char, utf8Mods_ | MOD_CTRL, ' ');
    utf8Mods_ = MOD_NONE;
    return;
  }
  if (b < 0x20) {
    if (b <= 0x1A) {
      emit(Key::Char, utf8Mods_ | MOD_CTRL, 'a' + (b - 1));
    } else {
      // 0x1C..0x1F: Ctrl+\ ] ^ _
      static const char kPunct[] = {'\\', ']', '^', '_'};
      emit(Key::Char, utf8Mods_ | MOD_CTRL, static_cast<uint8_t>(kPunct[b - 0x1C]));
    }
    utf8Mods_ = MOD_NONE;
    return;
  }
  if (b < 0x80) {
    emit(Key::Char, utf8Mods_, b);
    utf8Mods_ = MOD_NONE;
    return;
  }
  // UTF-8 lead byte
  if ((b & 0xE0) == 0xC0) {
    utf8Cp_ = b & 0x1F;
    utf8Remaining_ = 1;
  } else if ((b & 0xF0) == 0xE0) {
    utf8Cp_ = b & 0x0F;
    utf8Remaining_ = 2;
  } else if ((b & 0xF8) == 0xF0) {
    utf8Cp_ = b & 0x07;
    utf8Remaining_ = 3;
  } else {
    utf8Mods_ = MOD_NONE;  // stray continuation byte: drop
    return;
  }
  state_ = State::Utf8;
}

void SerialKeyDecoder::feed(uint8_t b, uint32_t nowMs) {
  switch (state_) {
    case State::Ground:
      handleGround(b);
      if (state_ == State::Esc) escStartMs_ = nowMs;
      return;

    case State::Esc:
      if (b == '[') {
        state_ = State::Csi;
        paramCount_ = 0;
        for (int& p : params_) p = 0;
        return;
      }
      if (b == 'O') {
        state_ = State::Ss3;
        return;
      }
      if (b == 0x1B) {
        // ESC ESC: the first was a real Escape key press.
        emit(Key::Escape);
        escStartMs_ = nowMs;
        return;
      }
      // ESC + key is how terminals send Alt+key.
      state_ = State::Ground;
      utf8Mods_ = MOD_ALT;
      handleGround(b);
      if (state_ == State::Esc) escStartMs_ = nowMs;
      return;

    case State::Csi:
      if (b >= '0' && b <= '9') {
        if (paramCount_ == 0) paramCount_ = 1;
        int& p = params_[paramCount_ - 1];
        if (p < 1000) p = p * 10 + (b - '0');
        return;
      }
      if (b == ';') {
        if (paramCount_ == 0) paramCount_ = 1;
        if (paramCount_ < kMaxParams) paramCount_++;
        return;
      }
      if (b >= 0x40 && b <= 0x7E) {
        state_ = State::Ground;
        finishCsi(b);
        return;
      }
      if (b < 0x20 || b > 0x7E) {
        // Malformed sequence; resync on this byte.
        state_ = State::Ground;
        handleGround(b);
      }
      return;

    case State::Ss3:
      state_ = State::Ground;
      finishSs3(b);
      return;

    case State::Utf8:
      if ((b & 0xC0) != 0x80) {
        // Truncated sequence; resync.
        state_ = State::Ground;
        utf8Remaining_ = 0;
        handleGround(b);
        return;
      }
      utf8Cp_ = (utf8Cp_ << 6) | (b & 0x3F);
      if (--utf8Remaining_ == 0) {
        state_ = State::Ground;
        emit(Key::Char, utf8Mods_, utf8Cp_);
        utf8Mods_ = MOD_NONE;
      }
      return;
  }
}

void SerialKeyDecoder::finishCsi(uint8_t final) {
  if (final == '~') {
    const int code = paramCount_ > 0 ? params_[0] : 0;
    const uint8_t mods = paramCount_ > 1 ? xtermMods(params_[1]) : static_cast<uint8_t>(MOD_NONE);
    emit(tildeKey(code), mods);
    return;
  }
  if (final == 'Z') {  // Shift+Tab
    emit(Key::Tab, MOD_SHIFT);
    return;
  }
  const uint8_t mods = paramCount_ > 1 ? xtermMods(params_[1]) : static_cast<uint8_t>(MOD_NONE);
  emit(letterKey(final), mods);
}

void SerialKeyDecoder::finishSs3(uint8_t final) { emit(letterKey(final)); }

}  // namespace keyinput
