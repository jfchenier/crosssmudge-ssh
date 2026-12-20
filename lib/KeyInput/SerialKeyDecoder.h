#pragma once

#include <cstddef>
#include <cstdint>

#include "KeyEvent.h"

namespace keyinput {

// Turns the byte stream a terminal app sends over USB serial into KeyEvents:
// UTF-8 text, control characters (Ctrl+A..Z, Enter, Tab, Backspace) and the
// common VT100/xterm escape sequences for arrows, Home/End, PageUp/Down,
// Insert/Delete and F1-F12, including xterm modifier parameters (ESC[1;5A).
//
// A lone ESC is ambiguous with the start of a sequence, so it is held until
// either another byte arrives or flush() is called after escTimeoutMs of
// silence. Pure logic, no Arduino dependencies, so it is unit tested on host.
class SerialKeyDecoder {
 public:
  using Sink = void (*)(const KeyEvent& ev, void* ctx);

  static constexpr uint32_t kEscTimeoutMs = 50;

  SerialKeyDecoder(Sink sink, void* ctx) : sink_(sink), ctx_(ctx) {}

  void feed(uint8_t byte, uint32_t nowMs);
  void feed(const uint8_t* data, size_t len, uint32_t nowMs) {
    for (size_t i = 0; i < len; i++) feed(data[i], nowMs);
  }
  // Emit a pending lone ESC (or Alt-less partial sequence) once the line has
  // been quiet for kEscTimeoutMs. Call regularly from the main loop.
  void flush(uint32_t nowMs);
  void reset();

 private:
  enum class State : uint8_t { Ground, Esc, Csi, Ss3, Utf8 };

  void emit(Key key, uint8_t mods = MOD_NONE, uint32_t cp = 0);
  void handleGround(uint8_t b);
  void finishCsi(uint8_t final);
  void finishSs3(uint8_t final);

  Sink sink_;
  void* ctx_;
  State state_ = State::Ground;
  uint32_t escStartMs_ = 0;
  // CSI parameters, e.g. "1;5" in ESC[1;5A
  static constexpr int kMaxParams = 4;
  int params_[kMaxParams] = {};
  int paramCount_ = 0;
  // UTF-8 accumulation
  uint32_t utf8Cp_ = 0;
  uint8_t utf8Remaining_ = 0;
  uint8_t utf8Mods_ = MOD_NONE;
  // Swallow the LF of a CRLF pair so Enter is reported once.
  bool lastWasCr_ = false;
};

}  // namespace keyinput
