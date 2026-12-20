#pragma once

#include <cstdint>

// Device-independent key events. Every keyboard source (USB serial today, a
// BLE HID keyboard later) produces these, so apps never see where a key came
// from.
namespace keyinput {

enum class Key : uint8_t {
  None = 0,
  Char,  // printable character; see KeyEvent::codepoint
  Enter,
  Backspace,
  Tab,
  Escape,
  Up,
  Down,
  Left,
  Right,
  Home,
  End,
  PageUp,
  PageDown,
  Insert,
  Delete,
  F1,
  F2,
  F3,
  F4,
  F5,
  F6,
  F7,
  F8,
  F9,
  F10,
  F11,
  F12,
};

enum Modifier : uint8_t {
  MOD_NONE = 0,
  MOD_SHIFT = 1 << 0,
  MOD_ALT = 1 << 1,
  MOD_CTRL = 1 << 2,
};

struct KeyEvent {
  Key key = Key::None;
  uint8_t modifiers = MOD_NONE;
  // Unicode code point for Key::Char. For Ctrl+letter this is the lowercase
  // letter ('c' for Ctrl+C) and MOD_CTRL is set.
  uint32_t codepoint = 0;
  bool repeat = false;

  bool operator==(const KeyEvent& o) const {
    return key == o.key && modifiers == o.modifiers && codepoint == o.codepoint && repeat == o.repeat;
  }
};

// Stable lowercase name used by the Lua API ("char", "enter", "f1", ...).
const char* keyName(Key key);

// Encode a code point as UTF-8 into out (at least 5 bytes). Returns length.
int encodeUtf8(uint32_t codepoint, char* out);

}  // namespace keyinput
