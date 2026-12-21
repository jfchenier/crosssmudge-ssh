#pragma once

#include <string>

#include "KeyEvent.h"

namespace term {

// Bytes an xterm sends for a key, so the remote shell sees the same input a
// desktop terminal would produce. appCursor selects ESC O A style arrows
// (DECCKM, set by full-screen programs).
std::string encodeKey(const keyinput::KeyEvent& ev, bool appCursor);

// Bytes to send for pasted text. Line ends become CR like typed Enter, and
// control characters other than Tab are dropped so a paste can't run
// terminal commands. With bracketed paste (mode 2004) the text is wrapped in
// ESC [200~ ... ESC [201~ so shells insert it instead of running each line.
std::string encodePaste(const std::string& text, bool bracketed);

}  // namespace term
