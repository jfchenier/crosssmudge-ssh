#include "HidLayout.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <iterator>

namespace keyinput {

namespace {

// US base characters for Ctrl combinations when the layout's key is not an
// ASCII character (a dead key, or é on Canadian French). Index = usage.
constexpr char kUsBase[0x39] = {
    0,   0,   0,   0,   'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h',  'i',  'j', 'k',  'l', 'm', 'n', 'o',
    'p', 'q', 'r', 's', 't', 'u', 'v', 'w', 'x', 'y', 'z', '1',  '2',  '3', '4',  '5', '6', '7', '8',
    '9', '0', 0,   0,   0,   0,   ' ', '-', '=', '[', ']', '\\', '\\', ';', '\'', '`', ',', '.', '/',
};

struct Composition {
  uint16_t accent;
  char base;
  uint16_t result;
};

// Dead accent + base letter -> precomposed character (Latin-1 and Latin
// Extended-A, which covers French, Spanish, Portuguese, German and Nordic).
constexpr Composition kCompositions[] = {
    // circumflex ^
    {'^', 'a', 0xE2},
    {'^', 'e', 0xEA},
    {'^', 'i', 0xEE},
    {'^', 'o', 0xF4},
    {'^', 'u', 0xFB},
    {'^', 'A', 0xC2},
    {'^', 'E', 0xCA},
    {'^', 'I', 0xCE},
    {'^', 'O', 0xD4},
    {'^', 'U', 0xDB},
    {'^', 'c', 0x109},
    {'^', 'C', 0x108},
    {'^', 'g', 0x11D},
    {'^', 'G', 0x11C},
    {'^', 'h', 0x125},
    {'^', 'H', 0x124},
    {'^', 'j', 0x135},
    {'^', 'J', 0x134},
    {'^', 's', 0x15D},
    {'^', 'S', 0x15C},
    {'^', 'w', 0x175},
    {'^', 'W', 0x174},
    {'^', 'y', 0x177},
    {'^', 'Y', 0x176},
    // diaeresis ¨
    {0xA8, 'a', 0xE4},
    {0xA8, 'e', 0xEB},
    {0xA8, 'i', 0xEF},
    {0xA8, 'o', 0xF6},
    {0xA8, 'u', 0xFC},
    {0xA8, 'y', 0xFF},
    {0xA8, 'A', 0xC4},
    {0xA8, 'E', 0xCB},
    {0xA8, 'I', 0xCF},
    {0xA8, 'O', 0xD6},
    {0xA8, 'U', 0xDC},
    {0xA8, 'Y', 0x178},
    // grave `
    {'`', 'a', 0xE0},
    {'`', 'e', 0xE8},
    {'`', 'i', 0xEC},
    {'`', 'o', 0xF2},
    {'`', 'u', 0xF9},
    {'`', 'A', 0xC0},
    {'`', 'E', 0xC8},
    {'`', 'I', 0xCC},
    {'`', 'O', 0xD2},
    {'`', 'U', 0xD9},
    // acute ´
    {0xB4, 'a', 0xE1},
    {0xB4, 'e', 0xE9},
    {0xB4, 'i', 0xED},
    {0xB4, 'o', 0xF3},
    {0xB4, 'u', 0xFA},
    {0xB4, 'y', 0xFD},
    {0xB4, 'A', 0xC1},
    {0xB4, 'E', 0xC9},
    {0xB4, 'I', 0xCD},
    {0xB4, 'O', 0xD3},
    {0xB4, 'U', 0xDA},
    {0xB4, 'Y', 0xDD},
    {0xB4, 'c', 0x107},
    {0xB4, 'C', 0x106},
    {0xB4, 'n', 0x144},
    {0xB4, 'N', 0x143},
    {0xB4, 's', 0x15B},
    {0xB4, 'S', 0x15A},
    {0xB4, 'z', 0x17A},
    {0xB4, 'Z', 0x179},
    // cedilla ¸
    {0xB8, 'c', 0xE7},
    {0xB8, 'C', 0xC7},
    {0xB8, 's', 0x15F},
    {0xB8, 'S', 0x15E},
    {0xB8, 't', 0x163},
    {0xB8, 'T', 0x162},
    // tilde ~
    {'~', 'a', 0xE3},
    {'~', 'n', 0xF1},
    {'~', 'o', 0xF5},
    {'~', 'A', 0xC3},
    {'~', 'N', 0xD1},
    {'~', 'O', 0xD5},
    // ring ˚
    {0x2DA, 'a', 0xE5},
    {0x2DA, 'A', 0xC5},
    {0x2DA, 'u', 0x16F},
    {0x2DA, 'U', 0x16E},
};

bool isAccent(uint32_t cp) {
  return cp == '^' || cp == 0xA8 || cp == '`' || cp == 0xB4 || cp == 0xB8 || cp == '~' || cp == 0x2DA;
}

// Decode exactly one UTF-8 character. Returns 0 when s is not one character.
uint32_t decodeSingleUtf8(const std::string& s) {
  if (s.empty()) return 0;
  const auto* p = reinterpret_cast<const unsigned char*>(s.data());
  uint32_t cp;
  size_t n;
  if (p[0] < 0x80) {
    cp = p[0];
    n = 1;
  } else if ((p[0] & 0xE0) == 0xC0) {
    cp = p[0] & 0x1F;
    n = 2;
  } else if ((p[0] & 0xF0) == 0xE0) {
    cp = p[0] & 0x0F;
    n = 3;
  } else if ((p[0] & 0xF8) == 0xF0) {
    cp = p[0] & 0x07;
    n = 4;
  } else {
    return 0;
  }
  if (s.size() != n) return 0;
  for (size_t i = 1; i < n; i++) {
    if ((p[i] & 0xC0) != 0x80) return 0;
    cp = (cp << 6) | (p[i] & 0x3F);
  }
  return cp;
}

// Returns false for a malformed field.
bool parseField(const std::string& tok, uint32_t& out) {
  if (tok == "none") {
    out = 0;
    return true;
  }
  if (tok == "space") {
    out = ' ';
    return true;
  }
  if (tok.size() > 2 && (tok[0] == 'U' || tok[0] == 'u') && tok[1] == '+') {
    char* end = nullptr;
    const unsigned long v = std::strtoul(tok.c_str() + 2, &end, 16);
    if (!end || *end != '\0' || v == 0 || v > 0x10FFFF) return false;
    out = static_cast<uint32_t>(v);
    return true;
  }
  if (tok.rfind("dead:", 0) == 0) {
    const uint32_t accent = decodeSingleUtf8(tok.substr(5));
    if (!isAccent(accent)) return false;
    out = accent | HidLayout::kDeadFlag;
    return true;
  }
  out = decodeSingleUtf8(tok);
  return out != 0;
}

std::string trim(const std::string& s) {
  size_t a = 0;
  size_t b = s.size();
  while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) a++;
  while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) b--;
  return s.substr(a, b - a);
}

Key specialKey(uint8_t usage) {
  switch (usage) {
    case 0x28:
    case 0x58:
      return Key::Enter;
    case 0x29:
      return Key::Escape;
    case 0x2A:
      return Key::Backspace;
    case 0x2B:
      return Key::Tab;
    case 0x49:
      return Key::Insert;
    case 0x4A:
      return Key::Home;
    case 0x4B:
      return Key::PageUp;
    case 0x4C:
      return Key::Delete;
    case 0x4D:
      return Key::End;
    case 0x4E:
      return Key::PageDown;
    case 0x4F:
      return Key::Right;
    case 0x50:
      return Key::Left;
    case 0x51:
      return Key::Down;
    case 0x52:
      return Key::Up;
    default:
      break;
  }
  if (usage >= 0x3A && usage <= 0x45) return static_cast<Key>(static_cast<uint8_t>(Key::F1) + (usage - 0x3A));
  return Key::None;
}

// Keypad keys type the same characters on every layout (Num Lock assumed on).
uint32_t keypadChar(uint8_t usage) {
  switch (usage) {
    case 0x54:
      return '/';
    case 0x55:
      return '*';
    case 0x56:
      return '-';
    case 0x57:
      return '+';
    case 0x62:
      return '0';
    case 0x63:
      return '.';
    default:
      break;
  }
  if (usage >= 0x59 && usage <= 0x61) return '1' + (usage - 0x59);
  return 0;
}

}  // namespace

bool HidLayout::parse(const char* text, size_t len, std::string* error) {
  name_.clear();
  hasAltGr_ = false;
  std::memset(map_, 0, sizeof(map_));
  int keys = 0;
  int lineNo = 0;
  size_t pos = 0;
  auto fail = [&](const char* what) {
    if (error) *error = "line " + std::to_string(lineNo) + ": " + what;
    return false;
  };
  while (pos < len) {
    size_t eol = pos;
    while (eol < len && text[eol] != '\n') eol++;
    std::string line = trim(std::string(text + pos, eol - pos));
    pos = eol + 1;
    lineNo++;
    if (line.empty() || line[0] == '#') continue;
    if (line.rfind("name:", 0) == 0) {
      name_ = trim(line.substr(5));
      continue;
    }
    if (line.rfind("altgr:", 0) == 0) {
      const std::string v = trim(line.substr(6));
      hasAltGr_ = v == "yes" || v == "true" || v == "1";
      continue;
    }
    // usage followed by up to four fields, separated by spaces or tabs.
    std::string toks[1 + kLevels];
    int n = 0;
    size_t i = 0;
    while (i < line.size()) {
      while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) i++;
      if (i >= line.size()) break;
      size_t j = i;
      while (j < line.size() && line[j] != ' ' && line[j] != '\t') j++;
      if (n == 1 + kLevels) return fail("too many fields");
      toks[n++] = line.substr(i, j - i);
      i = j;
    }
    if (n < 2) return fail("expected a usage and at least one character");
    char* end = nullptr;
    const unsigned long usage = std::strtoul(toks[0].c_str(), &end, 16);
    if (!end || *end != '\0' || usage >= static_cast<unsigned long>(kUsages)) return fail("bad usage id");
    for (int level = 0; level < n - 1; level++) {
      uint32_t v = 0;
      if (!parseField(toks[level + 1], v)) return fail("bad character field");
      map_[usage][level] = v;
      if (level >= 2 && v != 0) hasAltGr_ = true;
    }
    keys++;
  }
  if (keys == 0) {
    lineNo = 0;
    return fail("no keys defined");
  }
  if (name_.empty()) name_ = "Custom";
  return true;
}

bool HidLayout::loadBuiltin(const char* id) {
  const char* text = builtinText(id);
  return text && parse(text, std::strlen(text));
}

uint32_t HidLayout::entry(uint8_t usage, int level) const {
  if (usage >= kUsages || level < 0 || level >= kLevels) return 0;
  return map_[usage][level];
}

uint32_t HidKeyTranslator::compose(uint32_t accent, uint32_t base) {
  const auto* end = std::end(kCompositions);
  const auto* it = std::find_if(std::begin(kCompositions), end, [&](const Composition& c) {
    return c.accent == accent && static_cast<uint32_t>(static_cast<unsigned char>(c.base)) == base;
  });
  return it == end ? 0 : it->result;
}

bool HidKeyTranslator::isCasePair(uint32_t lower, uint32_t upper) {
  if (lower >= 'a' && lower <= 'z') return upper == lower - 0x20;
  if (lower >= 0xE0 && lower <= 0xFE && lower != 0xF7) return upper == lower - 0x20;     // Latin-1
  if (lower >= 0x3B1 && lower <= 0x3C9 && lower != 0x3C2) return upper == lower - 0x20;  // Greek
  if (lower >= 0x430 && lower <= 0x44F) return upper == lower - 0x20;                    // Cyrillic
  if (lower >= 0x450 && lower <= 0x45F) return upper == lower - 0x50;                    // Cyrillic Ѐ-Џ
  return false;
}

int HidKeyTranslator::translate(uint8_t usage, uint8_t hidMods, KeyEvent out[2]) {
  if (usage == kCapsLockUsage) {
    capsLock_ = !capsLock_;
    return 0;
  }
  const bool shiftKey = (hidMods & (HID_MOD_LSHIFT | HID_MOD_RSHIFT)) != 0;
  const bool ctrl = (hidMods & (HID_MOD_LCTRL | HID_MOD_RCTRL)) != 0;
  const bool altGrLayout = layout_ && layout_->hasAltGr();
  const bool altGr = altGrLayout && (hidMods & HID_MOD_RALT) != 0;
  const bool alt = (hidMods & HID_MOD_LALT) != 0 || (!altGrLayout && (hidMods & HID_MOD_RALT) != 0);

  uint8_t mods = 0;
  if (ctrl) mods |= MOD_CTRL;
  if (alt) mods |= MOD_ALT;

  const Key special = specialKey(usage);
  if (special != Key::None) {
    pendingDead_ = 0;  // a non-character key cancels a pending accent
    out[0] = KeyEvent{};
    out[0].key = special;
    out[0].modifiers = static_cast<uint8_t>(mods | (shiftKey ? MOD_SHIFT : 0));
    return 1;
  }

  if (const uint32_t kp = keypadChar(usage)) {
    out[0] = KeyEvent{};
    out[0].key = Key::Char;
    out[0].codepoint = kp;
    out[0].modifiers = mods;
    pendingDead_ = 0;
    return 1;
  }

  if (!layout_ || usage >= HidLayout::kUsages) return 0;

  // Caps Lock flips Shift on letter keys only.
  bool shift = shiftKey;
  if (capsLock_ && !altGr) {
    const uint32_t plain = layout_->entry(usage, 0);
    const uint32_t shifted = layout_->entry(usage, 1);
    if (!(plain & HidLayout::kDeadFlag) && isCasePair(plain, shifted)) shift = !shift;
  }

  if (ctrl && !altGr) {
    // Ctrl combinations use the letter printed on the key, falling back to
    // the US character for keys that are not plain ASCII on this layout.
    uint32_t c = layout_->entry(usage, 0);
    if ((c & HidLayout::kDeadFlag) || c == 0 || c > 0x7E) c = usage < sizeof(kUsBase) ? kUsBase[usage] : 0;
    if (c == 0) return 0;
    if (c >= 'A' && c <= 'Z') c = c - 'A' + 'a';
    pendingDead_ = 0;
    out[0] = KeyEvent{};
    out[0].key = Key::Char;
    out[0].codepoint = c;
    out[0].modifiers = static_cast<uint8_t>(mods | (shiftKey ? MOD_SHIFT : 0));
    return 1;
  }

  const int level = (altGr ? 2 : 0) + (shift ? 1 : 0);
  uint32_t v = layout_->entry(usage, level);
  if (v == 0) return 0;

  if (v & HidLayout::kDeadFlag) {
    const uint32_t accent = v & ~HidLayout::kDeadFlag;
    if (alt) {
      // Alt+key sends the accent itself; dead keys make no sense for Meta.
      v = accent;
    } else if (pendingDead_ == 0) {
      pendingDead_ = accent;
      return 0;
    } else {
      // Second dead key: the first accent is typed on its own. Pressing the
      // same one twice types it once; a different one stays pending.
      const uint32_t first = pendingDead_;
      out[0] = KeyEvent{};
      out[0].key = Key::Char;
      out[0].codepoint = first;
      pendingDead_ = first == accent ? 0 : accent;
      return 1;
    }
  }

  int n = 0;
  if (pendingDead_ != 0) {
    const uint32_t accent = pendingDead_;
    pendingDead_ = 0;
    if (const uint32_t composed = compose(accent, v)) {
      v = composed;
    } else if (v == ' ') {
      v = accent;  // accent then space types the accent
    } else {
      out[n] = KeyEvent{};
      out[n].key = Key::Char;
      out[n].codepoint = accent;
      n++;
    }
  }
  out[n] = KeyEvent{};
  out[n].key = Key::Char;
  out[n].codepoint = v;
  out[n].modifiers = mods;
  return n + 1;
}

}  // namespace keyinput
