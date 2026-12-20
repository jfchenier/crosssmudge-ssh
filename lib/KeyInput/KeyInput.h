#pragma once

#include <cstddef>
#include <cstdint>

#include "KeyEvent.h"

// The input router: one place where every keyboard source delivers key
// events and where the foreground app collects them.
//
// Sources only deliver while capture is on. The foreground activity turns
// capture on when it wants keys (a Lua app that declares the "keyboard"
// permission) and off when it leaves, so typing never leaks into the reader
// or the home screen.
namespace keyinput {

enum Source : uint8_t {
  SOURCE_SERIAL = 1 << 0,
  SOURCE_BLE = 1 << 1,
};

void setCaptureEnabled(bool enabled);
bool captureEnabled();

// Deliver an event from a source. Dropped when capture is off.
void post(const KeyEvent& ev);
bool poll(KeyEvent& out);
// False when the queue is nearly full. Byte sources (USB serial) stop
// reading until the app catches up, so a paste is delayed, not truncated.
bool hasRoom();
void clear();
// True once after any event was accepted; the main loop uses it to keep the
// device awake while someone is typing.
bool takeActivity();

// Raw serial bytes, as read by the USB serial owner (UsbSerialFileTransfer).
// Decoded into events when capture is on, ignored otherwise.
void feedSerial(uint8_t byte, uint32_t nowMs);
// Emit a held lone ESC after the decoder timeout; call once per loop.
void tick(uint32_t nowMs);

// Which sources are currently able to type. Serial counts as connected while
// a host has the USB serial port open.
void setSourceConnected(Source source, bool connected);
uint8_t connectedSources();

}  // namespace keyinput
