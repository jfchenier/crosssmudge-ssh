#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "HidLayout.h"

using keyinput::HidKeyTranslator;
using keyinput::HidLayout;
using keyinput::Key;
using keyinput::KeyEvent;

namespace {

constexpr uint8_t kShift = keyinput::HID_MOD_LSHIFT;
constexpr uint8_t kCtrl = keyinput::HID_MOD_LCTRL;
constexpr uint8_t kAlt = keyinput::HID_MOD_LALT;
constexpr uint8_t kAltGr = keyinput::HID_MOD_RALT;

// HID usages used below.
constexpr uint8_t A = 0x04, C = 0x06, E = 0x08, M = 0x10, O = 0x12, U = 0x18, N2 = 0x1F, N3 = 0x20, SPACE = 0x2C,
                  LBRACKET = 0x2F, RBRACKET = 0x30, QUOTE = 0x34, SLASH = 0x38, GRAVE = 0x35, ISO = 0x64;

struct Typer {
  HidLayout layout;
  HidKeyTranslator tr;
  explicit Typer(const char* id) {
    if (!layout.loadBuiltin(id)) {
      std::string err;
      EXPECT_TRUE(layout.parse(layoutFile(id), &err)) << id << ": " << err;
    }
    tr.setLayout(&layout);
  }
  // Layouts that ship as SD card files, in docs/keyboard-layouts/.
  static std::string layoutFile(const std::string& id) {
    std::ifstream in(std::string(LAYOUT_DIR) + "/" + id + ".layout", std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
  }
  // Characters typed by a sequence of presses, as a UTF-32 string.
  std::u32string type(std::initializer_list<std::pair<uint8_t, uint8_t>> keys) {
    std::u32string s;
    for (const auto& k : keys) {
      KeyEvent ev[2];
      const int n = tr.translate(k.first, k.second, ev);
      for (int i = 0; i < n; i++) {
        if (ev[i].key == Key::Char) s.push_back(static_cast<char32_t>(ev[i].codepoint));
      }
    }
    return s;
  }
};

}  // namespace

TEST(HidLayoutTest, BuiltinsParse) {
  for (const char* const* id = HidLayout::builtinIds(); *id; id++) {
    HidLayout l;
    std::string err;
    ASSERT_TRUE(l.parse(HidLayout::builtinText(*id), &err)) << *id << ": " << err;
    EXPECT_FALSE(l.name().empty());
  }
}

TEST(HidLayoutTest, LayoutFilesParse) {
  int count = 0;
  for (const auto& entry : std::filesystem::directory_iterator(LAYOUT_DIR)) {
    if (entry.path().extension() != ".layout") continue;
    HidLayout l;
    std::string err;
    ASSERT_TRUE(l.parse(Typer::layoutFile(entry.path().stem().string()), &err)) << entry.path() << ": " << err;
    EXPECT_FALSE(l.name().empty());
    count++;
  }
  EXPECT_GT(count, 0);
}

TEST(HidLayoutTest, FrenchIsNotBuiltIn) {
  HidLayout l;
  EXPECT_FALSE(l.loadBuiltin("fr-ca"));
}

TEST(HidLayoutTest, UsBasics) {
  Typer t("us");
  EXPECT_EQ(t.type({{A, 0}, {A, kShift}, {N2, kShift}, {GRAVE, kShift}, {SPACE, 0}}), U"aA@~ ");
  EXPECT_FALSE(t.layout.hasAltGr());
}

TEST(HidLayoutTest, UsRightAltIsAlt) {
  Typer t("us");
  KeyEvent ev[2];
  ASSERT_EQ(t.tr.translate(A, kAltGr, ev), 1);
  EXPECT_EQ(ev[0].codepoint, 'a');
  EXPECT_EQ(ev[0].modifiers, keyinput::MOD_ALT);
}

TEST(HidLayoutTest, SpecialKeysOnEveryLayout) {
  Typer t("fr-ca");
  KeyEvent ev[2];
  ASSERT_EQ(t.tr.translate(0x3A, 0, ev), 1);
  EXPECT_EQ(ev[0].key, Key::F1);
  ASSERT_EQ(t.tr.translate(0x45, 0, ev), 1);
  EXPECT_EQ(ev[0].key, Key::F12);
  ASSERT_EQ(t.tr.translate(0x52, kShift, ev), 1);
  EXPECT_EQ(ev[0].key, Key::Up);
  EXPECT_EQ(ev[0].modifiers, keyinput::MOD_SHIFT);
  ASSERT_EQ(t.tr.translate(0x2B, 0, ev), 1);
  EXPECT_EQ(ev[0].key, Key::Tab);
  ASSERT_EQ(t.tr.translate(0x49, 0, ev), 1);
  EXPECT_EQ(ev[0].key, Key::Insert);
  ASSERT_EQ(t.tr.translate(0x59, 0, ev), 1);  // keypad 1
  EXPECT_EQ(ev[0].codepoint, '1');
}

TEST(HidLayoutTest, CanadianFrenchLevels) {
  Typer t("fr-ca");
  EXPECT_TRUE(t.layout.hasAltGr());
  EXPECT_EQ(t.type({{N2, kShift}, {N2, kAltGr}, {N3, kShift}, {SLASH, 0}, {SLASH, kShift}}), U"\"@/éÉ");
  EXPECT_EQ(t.type({{GRAVE, 0}, {GRAVE, kShift}, {GRAVE, kAltGr}}), U"#|\\");
  EXPECT_EQ(t.type({{ISO, 0}, {ISO, kShift}, {M, kAltGr}, {O, kAltGr}}), U"«»µ§");
  EXPECT_EQ(t.type({{LBRACKET, kAltGr}, {RBRACKET, kAltGr}, {QUOTE, kAltGr}}), U"[]{");
}

TEST(HidLayoutTest, CanadianFrenchDeadKeys) {
  Typer t("fr-ca");
  EXPECT_EQ(t.type({{LBRACKET, 0}, {E, 0}}), U"ê");         // ^ e
  EXPECT_EQ(t.type({{RBRACKET, kShift}, {E, 0}}), U"ë");    // ¨ e
  EXPECT_EQ(t.type({{RBRACKET, 0}, {C, kShift}}), U"Ç");    // ¸ C
  EXPECT_EQ(t.type({{QUOTE, 0}, {A, 0}}), U"à");            // ` a
  EXPECT_EQ(t.type({{SLASH, kAltGr}, {U, 0}}), U"ú");       // ´ u
  EXPECT_EQ(t.type({{LBRACKET, 0}, {SPACE, 0}}), U"^");     // accent alone
  EXPECT_EQ(t.type({{LBRACKET, 0}, {LBRACKET, 0}}), U"^");  // same dead key twice
  EXPECT_EQ(t.type({{LBRACKET, 0}, {N2, 0}}), U"^2");       // no composition
  EXPECT_EQ(t.type({{QUOTE, 0}, {LBRACKET, 0}, {O, 0}}), U"`ô");
}

TEST(HidLayoutTest, SpecialKeyCancelsDeadKey) {
  Typer t("fr-ca");
  KeyEvent ev[2];
  EXPECT_EQ(t.tr.translate(LBRACKET, 0, ev), 0);
  ASSERT_EQ(t.tr.translate(0x2A, 0, ev), 1);
  EXPECT_EQ(ev[0].key, Key::Backspace);
  EXPECT_EQ(t.type({{E, 0}}), U"e");
}

TEST(HidLayoutTest, CtrlUsesLetterAndUsFallback) {
  Typer t("fr-ca");
  KeyEvent ev[2];
  ASSERT_EQ(t.tr.translate(C, kCtrl, ev), 1);
  EXPECT_EQ(ev[0].codepoint, 'c');
  EXPECT_EQ(ev[0].modifiers, keyinput::MOD_CTRL);
  // Ctrl on a dead key falls back to the US character (Ctrl+[ = Esc in a terminal).
  ASSERT_EQ(t.tr.translate(LBRACKET, kCtrl, ev), 1);
  EXPECT_EQ(ev[0].codepoint, '[');
  ASSERT_EQ(t.tr.translate(SLASH, kCtrl, ev), 1);
  EXPECT_EQ(ev[0].codepoint, '/');
}

TEST(HidLayoutTest, LeftAltIsMeta) {
  Typer t("fr-ca");
  KeyEvent ev[2];
  ASSERT_EQ(t.tr.translate(0x1C /* y */, kAlt, ev), 1);
  EXPECT_EQ(ev[0].codepoint, 'y');
  EXPECT_EQ(ev[0].modifiers, keyinput::MOD_ALT);
}

TEST(HidLayoutTest, CustomLayoutText) {
  HidLayout l;
  std::string err;
  ASSERT_TRUE(l.parse("# test\nname: Mine\n04 q Q\n2C space space U+00A0\n2F dead:¨\n", &err)) << err;
  EXPECT_EQ(l.name(), "Mine");
  EXPECT_TRUE(l.hasAltGr());
  EXPECT_EQ(l.entry(0x04, 0), static_cast<uint32_t>('q'));
  EXPECT_EQ(l.entry(0x2C, 2), 0xA0u);
  EXPECT_EQ(l.entry(0x2F, 0), 0xA8u | HidLayout::kDeadFlag);
}

TEST(HidLayoutTest, RejectsBadText) {
  HidLayout l;
  std::string err;
  EXPECT_FALSE(l.parse("name: empty\n", &err));
  EXPECT_FALSE(l.parse("ZZ a\n", &err));
  EXPECT_NE(err.find("line 1"), std::string::npos);
  EXPECT_FALSE(l.parse("04 ab\n", &err));
  EXPECT_FALSE(l.parse("04 dead:x\n", &err));
}

TEST(HidLayoutTest, CapsLockAffectsLettersOnly) {
  Typer t("fr-ca");
  constexpr uint8_t CAPS = 0x39, N1 = 0x1E;
  EXPECT_EQ(t.type({{CAPS, 0}, {A, 0}, {A, kShift}, {SLASH, 0}, {N1, 0}, {N2, kShift}}), U"AaÉ1\"");
  EXPECT_TRUE(t.tr.capsLock());
  // Dead accents still compose with the flipped case.
  EXPECT_EQ(t.type({{LBRACKET, 0}, {E, 0}}), U"Ê");
  EXPECT_EQ(t.type({{CAPS, 0}, {A, 0}}), U"a");
  EXPECT_FALSE(t.tr.capsLock());
}

TEST(HidLayoutTest, CapsLockKeepsCtrlUnshifted) {
  Typer t("us");
  constexpr uint8_t CAPS = 0x39;
  KeyEvent ev[2];
  t.tr.translate(CAPS, 0, ev);
  ASSERT_EQ(t.tr.translate(C, kCtrl, ev), 1);
  EXPECT_EQ(ev[0].codepoint, static_cast<uint32_t>('c'));
  EXPECT_EQ(ev[0].modifiers & keyinput::MOD_SHIFT, 0);
}
