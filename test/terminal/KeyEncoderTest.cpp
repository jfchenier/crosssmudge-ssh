#include <gtest/gtest.h>

#include "KeyEncoder.h"

using keyinput::Key;
using keyinput::KeyEvent;

namespace {
KeyEvent k(Key key, uint8_t mods = 0, uint32_t cp = 0) {
  KeyEvent e;
  e.key = key;
  e.modifiers = mods;
  e.codepoint = cp;
  return e;
}
}  // namespace

TEST(KeyEncoder, TextAndControl) {
  EXPECT_EQ(term::encodeKey(k(Key::Char, 0, 'a'), false), "a");
  EXPECT_EQ(term::encodeKey(k(Key::Char, 0, 0xE9), false), "\xC3\xA9");
  EXPECT_EQ(term::encodeKey(k(Key::Char, keyinput::MOD_CTRL, 'c'), false), "\x03");
  EXPECT_EQ(term::encodeKey(k(Key::Char, keyinput::MOD_ALT, 'b'), false),
            "\x1b"
            "b");
  EXPECT_EQ(term::encodeKey(k(Key::Enter), false), "\r");
  EXPECT_EQ(term::encodeKey(k(Key::Backspace), false), "\x7f");
  EXPECT_EQ(term::encodeKey(k(Key::Tab, keyinput::MOD_SHIFT), false), "\x1b[Z");
}

TEST(KeyEncoder, CursorKeysFollowMode) {
  EXPECT_EQ(term::encodeKey(k(Key::Up), false), "\x1b[A");
  EXPECT_EQ(term::encodeKey(k(Key::Up), true), "\x1bOA");
  EXPECT_EQ(term::encodeKey(k(Key::Right, keyinput::MOD_CTRL), true), "\x1b[1;5C");
}

TEST(KeyEncoder, EditingAndFunctionKeys) {
  EXPECT_EQ(term::encodeKey(k(Key::Delete), false), "\x1b[3~");
  EXPECT_EQ(term::encodeKey(k(Key::PageDown), false), "\x1b[6~");
  EXPECT_EQ(term::encodeKey(k(Key::F1), false), "\x1bOP");
  EXPECT_EQ(term::encodeKey(k(Key::F5), false), "\x1b[15~");
  EXPECT_EQ(term::encodeKey(k(Key::F12, keyinput::MOD_SHIFT), false), "\x1b[24;2~");
}

TEST(KeyEncoder, PasteText) {
  EXPECT_EQ(term::encodePaste("ls -la\nexit\r\n", false), "ls -la\rexit\r");
  EXPECT_EQ(term::encodePaste("a\tb", false), "a\tb");
  // Control characters (an embedded ESC sequence, Ctrl+C) are dropped.
  EXPECT_EQ(term::encodePaste("x\x1b[201~y\x03z", false), "x[201~yz");
  EXPECT_EQ(term::encodePaste("\xC3\xA9t\xC3\xA9", false), "\xC3\xA9t\xC3\xA9");
  EXPECT_EQ(term::encodePaste("one\ntwo", true), "\x1b[200~one\rtwo\x1b[201~");
}
