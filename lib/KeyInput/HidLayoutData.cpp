// The built-in keyboard layout (US), in the same text format as layout files on the
// SD card (see HidLayout.h). Other layouts ship as files under
// docs/keyboard-layouts/ and are copied to /.crosssmudge/keyboard/; a file
// named us.layout there replaces this one.
#include <cstring>

#include "HidLayout.h"

namespace keyinput {

namespace {

const char kUs[] = R"LAYOUT(# US English (QWERTY).
# usage plain shift altgr shift+altgr; see docs/ble-keyboard.md
name: US
04 a A
05 b B
06 c C
07 d D
08 e E
09 f F
0A g G
0B h H
0C i I
0D j J
0E k K
0F l L
10 m M
11 n N
12 o O
13 p P
14 q Q
15 r R
16 s S
17 t T
18 u U
19 v V
1A w W
1B x X
1C y Y
1D z Z
1E 1 !
1F 2 @
20 3 #
21 4 $
22 5 %
23 6 ^
24 7 &
25 8 *
26 9 (
27 0 )
2C space space
2D - _
2E = +
2F [ {
30 ] }
31 \ |
32 \ |
33 ; :
34 ' "
35 ` ~
36 , <
37 . >
38 / ?
64 \ |
)LAYOUT";

const char* const kIds[] = {"us", nullptr};

}  // namespace

const char* HidLayout::builtinText(const char* id) {
  if (!id) return nullptr;
  if (std::strcmp(id, "us") == 0) return kUs;
  return nullptr;
}

const char* const* HidLayout::builtinIds() { return kIds; }

}  // namespace keyinput
