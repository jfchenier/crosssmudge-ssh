// Built-in keyboard layouts, in the same text format as layout files on the
// SD card (see HidLayout.h). A file /.crosssmudge/keyboard/<id>.layout with
// the same id replaces the built-in one.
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

const char kFrCa[] = R"LAYOUT(# Canadian French (fr-CA, the Windows/Linux "Canadian French" layout).
# usage plain shift altgr shift+altgr; see docs/ble-keyboard.md
name: Canadian French
altgr: yes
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
10 m M µ
11 n N
12 o O §
13 p P ¶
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
1E 1 ! ±
1F 2 " @
20 3 / £
21 4 $ ¢
22 5 % ¤
23 6 ? ¬
24 7 & ¦
25 8 * ²
26 9 ( ³
27 0 ) ¼
2C space space U+00A0
2D - _ ½
2E = + ¾
2F dead:^ dead:^ [
30 dead:¸ dead:¨ ]
31 < > }
32 < > }
33 ; : ~
34 dead:` dead:` {
35 # | \
36 , '
37 . .
38 é É dead:´
64 « » °
)LAYOUT";

const char* const kIds[] = {"us", "fr-ca", nullptr};

}  // namespace

const char* HidLayout::builtinText(const char* id) {
  if (!id) return nullptr;
  if (std::strcmp(id, "us") == 0) return kUs;
  if (std::strcmp(id, "fr-ca") == 0) return kFrCa;
  return nullptr;
}

const char* const* HidLayout::builtinIds() { return kIds; }

}  // namespace keyinput
