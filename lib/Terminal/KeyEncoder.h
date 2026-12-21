#pragma once

#include <string>

#include "KeyEvent.h"

namespace term {

// Bytes an xterm sends for a key, so the remote shell sees the same input a
// desktop terminal would produce. appCursor selects ESC O A style arrows
// (DECCKM, set by full-screen programs).
std::string encodeKey(const keyinput::KeyEvent& ev, bool appCursor);

}  // namespace term
