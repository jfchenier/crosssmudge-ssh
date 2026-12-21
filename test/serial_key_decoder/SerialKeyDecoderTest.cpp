#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "KeyEventQueue.h"
#include "KeyInput.h"
#include "SerialKeyDecoder.h"

using namespace keyinput;

namespace {

struct Collector {
  std::vector<KeyEvent> events;
  static void sink(const KeyEvent& ev, void* ctx) { static_cast<Collector*>(ctx)->events.push_back(ev); }
};

KeyEvent ev(Key key, uint8_t mods = MOD_NONE, uint32_t cp = 0) {
  KeyEvent e;
  e.key = key;
  e.modifiers = mods;
  e.codepoint = cp;
  return e;
}

std::vector<KeyEvent> decode(const std::string& bytes, uint32_t flushAtMs = 1000) {
  Collector c;
  SerialKeyDecoder d(Collector::sink, &c);
  d.feed(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size(), 0);
  d.flush(flushAtMs);
  return c.events;
}

}  // namespace

TEST(SerialKeyDecoder, PlainAscii) {
  auto out = decode("ls");
  ASSERT_EQ(out.size(), 2u);
  EXPECT_EQ(out[0], ev(Key::Char, MOD_NONE, 'l'));
  EXPECT_EQ(out[1], ev(Key::Char, MOD_NONE, 's'));
}

TEST(SerialKeyDecoder, CrLfIsOneEnter) {
  auto out = decode("a\r\nb\rc\n");
  std::vector<KeyEvent> want = {ev(Key::Char, 0, 'a'), ev(Key::Enter),        ev(Key::Char, 0, 'b'),
                                ev(Key::Enter),        ev(Key::Char, 0, 'c'), ev(Key::Enter)};
  EXPECT_EQ(out, want);
}

TEST(SerialKeyDecoder, ControlKeys) {
  auto out = decode(std::string("\x03\x04\t\x7f\x08\x1c", 6));
  std::vector<KeyEvent> want = {
      ev(Key::Char, MOD_CTRL, 'c'), ev(Key::Char, MOD_CTRL, 'd'), ev(Key::Tab),
      ev(Key::Backspace),           ev(Key::Backspace),           ev(Key::Char, MOD_CTRL, '\\')};
  EXPECT_EQ(out, want);
}

TEST(SerialKeyDecoder, Utf8Accents) {
  auto out = decode("\xC3\xA9\xC3\xA0\xE2\x82\xAC");  // é à €
  std::vector<KeyEvent> want = {ev(Key::Char, 0, 0xE9), ev(Key::Char, 0, 0xE0), ev(Key::Char, 0, 0x20AC)};
  EXPECT_EQ(out, want);
}

TEST(SerialKeyDecoder, ArrowsCsiAndSs3) {
  auto out = decode("\x1b[A\x1b[B\x1bOC\x1bOD");
  std::vector<KeyEvent> want = {ev(Key::Up), ev(Key::Down), ev(Key::Right), ev(Key::Left)};
  EXPECT_EQ(out, want);
}

TEST(SerialKeyDecoder, TildeKeys) {
  auto out = decode("\x1b[1~\x1b[4~\x1b[3~\x1b[5~\x1b[6~\x1b[2~\x1b[15~\x1b[24~");
  std::vector<KeyEvent> want = {ev(Key::Home),     ev(Key::End),    ev(Key::Delete), ev(Key::PageUp),
                                ev(Key::PageDown), ev(Key::Insert), ev(Key::F5),     ev(Key::F12)};
  EXPECT_EQ(out, want);
}

TEST(SerialKeyDecoder, FunctionKeysSs3) {
  auto out = decode("\x1bOP\x1bOS");
  std::vector<KeyEvent> want = {ev(Key::F1), ev(Key::F4)};
  EXPECT_EQ(out, want);
}

TEST(SerialKeyDecoder, XtermModifiers) {
  auto out = decode("\x1b[1;5A\x1b[1;2D\x1b[3;3~\x1b[Z");
  std::vector<KeyEvent> want = {ev(Key::Up, MOD_CTRL), ev(Key::Left, MOD_SHIFT), ev(Key::Delete, MOD_ALT),
                                ev(Key::Tab, MOD_SHIFT)};
  EXPECT_EQ(out, want);
}

TEST(SerialKeyDecoder, AltLetter) {
  auto out = decode(
      "\x1b"
      "b\x1b"
      "f");
  std::vector<KeyEvent> want = {ev(Key::Char, MOD_ALT, 'b'), ev(Key::Char, MOD_ALT, 'f')};
  EXPECT_EQ(out, want);
}

TEST(SerialKeyDecoder, LoneEscWaitsForTimeout) {
  Collector c;
  SerialKeyDecoder d(Collector::sink, &c);
  d.feed(0x1B, 100);
  d.flush(120);
  EXPECT_TRUE(c.events.empty());
  d.flush(100 + SerialKeyDecoder::kEscTimeoutMs);
  ASSERT_EQ(c.events.size(), 1u);
  EXPECT_EQ(c.events[0], ev(Key::Escape));
}

TEST(SerialKeyDecoder, DoubleEscIsEscapeThenPending) {
  auto out = decode("\x1b\x1b");
  std::vector<KeyEvent> want = {ev(Key::Escape), ev(Key::Escape)};
  EXPECT_EQ(out, want);
}

TEST(SerialKeyDecoder, MalformedSequenceResyncs) {
  auto out = decode("\x1b[1\rx");
  std::vector<KeyEvent> want = {ev(Key::Enter), ev(Key::Char, 0, 'x')};
  EXPECT_EQ(out, want);
}

TEST(SerialKeyDecoder, TruncatedUtf8Resyncs) {
  auto out = decode("\xC3z");
  std::vector<KeyEvent> want = {ev(Key::Char, 0, 'z')};
  EXPECT_EQ(out, want);
}

TEST(KeyEventQueue, DropsOldestWhenFull) {
  KeyEventQueue<3> q;
  for (uint32_t i = 0; i < 5; i++) q.push(ev(Key::Char, 0, 'a' + i));
  EXPECT_EQ(q.size(), 3u);
  EXPECT_EQ(q.dropped(), 2u);
  KeyEvent out;
  ASSERT_TRUE(q.pop(out));
  EXPECT_EQ(out.codepoint, static_cast<uint32_t>('c'));
}

TEST(KeyInputRouter, IgnoresInputWithoutCapture) {
  setCaptureEnabled(false);
  feedSerial('x', 0);
  KeyEvent out;
  EXPECT_FALSE(poll(out));

  setCaptureEnabled(true);
  feedSerial('y', 0);
  ASSERT_TRUE(poll(out));
  EXPECT_EQ(out, ev(Key::Char, 0, 'y'));

  // Turning capture off discards anything still queued.
  feedSerial('z', 0);
  setCaptureEnabled(false);
  EXPECT_FALSE(poll(out));
}

TEST(KeyInputRouter, ConnectedSources) {
  setSourceConnected(SOURCE_SERIAL, true);
  setSourceConnected(SOURCE_BLE, true);
  setSourceConnected(SOURCE_BLE, false);
  EXPECT_EQ(connectedSources(), SOURCE_SERIAL);
}

TEST(KeyName, Names) {
  EXPECT_STREQ(keyName(Key::PageUp), "page_up");
  EXPECT_STREQ(keyName(Key::F10), "f10");
  char buf[5];
  EXPECT_EQ(encodeUtf8(0xE9, buf), 2);
  EXPECT_EQ(std::string(buf), "\xC3\xA9");
}

TEST(KeyInputRouter, BackPressureBeforeQueueFills) {
  setCaptureEnabled(false);
  setCaptureEnabled(true);
  int fed = 0;
  while (hasRoom() && fed < 1000) {
    feedSerial('a', 0);
    fed++;
  }
  EXPECT_LT(fed, 1000);
  KeyEvent out;
  int drained = 0;
  while (poll(out)) drained++;
  EXPECT_EQ(drained, fed);  // nothing was dropped
  EXPECT_TRUE(hasRoom());
  setCaptureEnabled(false);
}
