#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "KeyEvent.h"

// Keyboard layouts for HID keyboards (BLE today). A layout maps HID usage ids
// (USB HID Usage Tables, page 0x07) to characters on four levels: plain,
// Shift, AltGr and Shift+AltGr. Any level can be a dead key that combines with
// the next character (^ then e gives ê).
//
// Layouts are plain UTF-8 text so people can add their own on the SD card:
//
//   # Lines starting with # are comments. "name:" sets the display name and
//   # "altgr: yes" makes right Alt select levels 3 and 4.
//   name: Canadian French
//   # usage  plain  shift  altgr  shift+altgr
//   04       a      A
//   1F       2      "      @
//   2F       dead:^ dead:^ [
//   2C       space  space  U+00A0
//
// Each field is one character, "space", "none", U+XXXX, or dead:<accent>
// where the accent is one of ^ ¨ ` ´ ¸ ~ ˚. Lines can list fewer levels.
// Keys that are not characters (Enter, arrows, F1-F12, ...) never come from
// the layout, so every layout gets them.
namespace keyinput {

enum HidModifier : uint8_t {
  HID_MOD_LCTRL = 0x01,
  HID_MOD_LSHIFT = 0x02,
  HID_MOD_LALT = 0x04,
  HID_MOD_LGUI = 0x08,
  HID_MOD_RCTRL = 0x10,
  HID_MOD_RSHIFT = 0x20,
  HID_MOD_RALT = 0x40,  // AltGr on layouts that have one
  HID_MOD_RGUI = 0x80,
};

class HidLayout {
 public:
  static constexpr int kUsages = 0x68;  // keyboard usages that can carry characters
  static constexpr int kLevels = 4;
  // Flag on a level entry: the code point is a dead accent, not a character.
  static constexpr uint32_t kDeadFlag = 0x80000000u;

  // Parse layout text. Returns false (and leaves an error) when no key was
  // defined or a line is malformed.
  bool parse(const char* text, size_t len, std::string* error = nullptr);
  bool parse(const std::string& text, std::string* error = nullptr) { return parse(text.data(), text.size(), error); }

  // Built-in layouts: only "us". Others are layout files on the SD card
  // (docs/keyboard-layouts/). Returns false for other ids.
  bool loadBuiltin(const char* id);
  static const char* builtinText(const char* id);
  static const char* const* builtinIds();  // nullptr-terminated

  const std::string& name() const { return name_; }
  // Whether AltGr (right Alt) selects levels 3-4 instead of acting as Alt.
  bool hasAltGr() const { return hasAltGr_; }
  uint32_t entry(uint8_t usage, int level) const;

 private:
  std::string name_;
  uint32_t map_[kUsages][kLevels] = {};
  bool hasAltGr_ = false;
};

// Turns HID key presses into KeyEvents using a layout, with dead-key state.
class HidKeyTranslator {
 public:
  void setLayout(const HidLayout* layout) {
    layout_ = layout;
    pendingDead_ = 0;
  }

  // Caps Lock (HID usage 0x39) toggles this. While it is on, keys whose plain
  // and Shift characters are a lower/upper case pair (a/A, é/É) type the other
  // case; digits and symbols are not affected.
  bool capsLock() const { return capsLock_; }
  void setCapsLock(bool on) { capsLock_ = on; }

  // Translate one key press. Writes up to two events (a dead key followed by
  // a character it can't combine with gives both) and returns how many.
  int translate(uint8_t usage, uint8_t hidMods, KeyEvent out[2]);

  // Combine a dead accent with a base character. Returns 0 when there is no
  // precomposed character.
  static uint32_t compose(uint32_t accent, uint32_t base);

  // Whether upper is the capital of lower (ASCII, Latin-1, Greek, Cyrillic).
  static bool isCasePair(uint32_t lower, uint32_t upper);

  static constexpr uint8_t kCapsLockUsage = 0x39;

 private:
  const HidLayout* layout_ = nullptr;
  uint32_t pendingDead_ = 0;
  bool capsLock_ = false;
};

}  // namespace keyinput
