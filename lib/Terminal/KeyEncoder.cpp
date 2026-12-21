#include "KeyEncoder.h"

#include <cstdio>

namespace term {

namespace {

using keyinput::Key;

// xterm modifier parameter: 1 + (shift | alt<<1 | ctrl<<2)
int modParam(uint8_t mods) { return 1 + (mods & 0x07); }

std::string csiLetter(char letter, uint8_t mods, bool appCursor) {
  char buf[16];
  if (mods) {
    std::snprintf(buf, sizeof(buf), "\x1b[1;%d%c", modParam(mods), letter);
  } else if (appCursor) {
    std::snprintf(buf, sizeof(buf), "\x1bO%c", letter);
  } else {
    std::snprintf(buf, sizeof(buf), "\x1b[%c", letter);
  }
  return buf;
}

std::string csiTilde(int code, uint8_t mods) {
  char buf[16];
  if (mods) {
    std::snprintf(buf, sizeof(buf), "\x1b[%d;%d~", code, modParam(mods));
  } else {
    std::snprintf(buf, sizeof(buf), "\x1b[%d~", code);
  }
  return buf;
}

std::string ss3(char letter, uint8_t mods) {
  if (mods) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "\x1b[1;%d%c", modParam(mods), letter);
    return buf;
  }
  return std::string("\x1bO") + letter;
}

}  // namespace

std::string encodeKey(const keyinput::KeyEvent& ev, bool appCursor) {
  const uint8_t mods = ev.modifiers;
  const bool ctrl = mods & keyinput::MOD_CTRL;
  const bool alt = mods & keyinput::MOD_ALT;
  const std::string altPrefix = alt ? "\x1b" : "";

  switch (ev.key) {
    case Key::Char: {
      uint32_t cp = ev.codepoint;
      if (ctrl) {
        if (cp >= 'a' && cp <= 'z') return altPrefix + static_cast<char>(cp - 'a' + 1);
        if (cp >= 'A' && cp <= 'Z') return altPrefix + static_cast<char>(cp - 'A' + 1);
        switch (cp) {
          case ' ':
          case '@':
          case '2':
            return altPrefix + std::string(1, '\0');
          case '[':
          case '3':
            return altPrefix + "\x1b";
          case '\\':
          case '4':
            return altPrefix + "\x1c";
          case ']':
          case '5':
            return altPrefix + "\x1d";
          case '^':
          case '6':
            return altPrefix + "\x1e";
          case '_':
          case '-':
          case '7':
            return altPrefix + "\x1f";
          case '?':
          case '8':
            return altPrefix + "\x7f";
          default:
            break;
        }
      }
      char utf8[5];
      return altPrefix + std::string(utf8, static_cast<size_t>(keyinput::encodeUtf8(cp, utf8)));
    }
    case Key::Enter:
      return altPrefix + "\r";
    case Key::Backspace:
      return altPrefix + (ctrl ? "\x08" : "\x7f");
    case Key::Tab:
      return (mods & keyinput::MOD_SHIFT) ? "\x1b[Z" : altPrefix + "\t";
    case Key::Escape:
      return altPrefix + "\x1b";
    case Key::Up:
      return csiLetter('A', mods, appCursor);
    case Key::Down:
      return csiLetter('B', mods, appCursor);
    case Key::Right:
      return csiLetter('C', mods, appCursor);
    case Key::Left:
      return csiLetter('D', mods, appCursor);
    case Key::Home:
      return csiLetter('H', mods, appCursor);
    case Key::End:
      return csiLetter('F', mods, appCursor);
    case Key::Insert:
      return csiTilde(2, mods);
    case Key::Delete:
      return csiTilde(3, mods);
    case Key::PageUp:
      return csiTilde(5, mods);
    case Key::PageDown:
      return csiTilde(6, mods);
    case Key::F1:
      return ss3('P', mods);
    case Key::F2:
      return ss3('Q', mods);
    case Key::F3:
      return ss3('R', mods);
    case Key::F4:
      return ss3('S', mods);
    case Key::F5:
      return csiTilde(15, mods);
    case Key::F6:
      return csiTilde(17, mods);
    case Key::F7:
      return csiTilde(18, mods);
    case Key::F8:
      return csiTilde(19, mods);
    case Key::F9:
      return csiTilde(20, mods);
    case Key::F10:
      return csiTilde(21, mods);
    case Key::F11:
      return csiTilde(23, mods);
    case Key::F12:
      return csiTilde(24, mods);
    case Key::None:
      break;
  }
  return {};
}

std::string encodePaste(const std::string& text, bool bracketed) {
  std::string out;
  out.reserve(text.size() + 12);
  if (bracketed) out += "\x1b[200~";
  for (size_t i = 0; i < text.size(); i++) {
    const auto c = static_cast<unsigned char>(text[i]);
    if (c == '\r') {
      out += '\r';
      if (i + 1 < text.size() && text[i + 1] == '\n') i++;
    } else if (c == '\n') {
      out += '\r';
    } else if (c == '\t' || c >= 0x20) {
      if (c != 0x7F) out += static_cast<char>(c);
    }
  }
  if (bracketed) out += "\x1b[201~";
  return out;
}

}  // namespace term
