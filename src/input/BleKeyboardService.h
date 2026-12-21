#pragma once

#include <cstdint>
#include <string>
#include <vector>

// The Bluetooth LE keyboard, as a source for the key router (lib/KeyInput).
//
// The radio only runs while it is needed: when an app that takes keys is in
// the foreground (key capture is on) or the pairing screen is open, and only
// when a keyboard has been paired. Leaving the app turns the radio off and
// gives its RAM back to the reader. Bonds live in NVS (freeink-sdk
// BleKeyboardHost), so the keyboard reconnects by itself next time.
//
// Settings are in /.crosssmudge/keyboard/keyboard.conf ("layout=fr-ca").
// US is built in; other layouts are loaded from
// /.crosssmudge/keyboard/<id>.layout (a us.layout file wins over the built-in).
namespace blekbd {

// True when this firmware has the BLE keyboard host compiled in.
bool available();

// Call once per main loop iteration. Starts/stops the radio, reconnects,
// and posts translated key events to the router.
void loop(uint32_t nowMs);

// True while the BLE stack is running. The main loop keeps the CPU at full
// speed while it is, because the controller does not survive clock changes.
bool radioOn();

// Turns the radio off now. For the sleep path: the main loop, which normally does
// it, no longer runs while books are prepared on charge.
void stop();

// The pairing screen keeps the radio on while it is open, even with no
// keyboard paired yet.
void setPairingScreenOpen(bool open);

// Keyboard layout.
const std::string& layoutId();
const std::string& layoutName();
std::vector<std::string> layoutIds();  // built-ins plus .layout files on the SD card
// Select and save a layout. Returns false (and keeps the old one) when it
// can't be loaded; error says why.
bool setLayout(const std::string& id, std::string* error = nullptr);

// Caps Lock state (toggled by the keyboard's Caps Lock key).
bool capsLock();

// Feed one HID key press through the current layout, as if the keyboard had
// sent it. Used by the simulator test harness.
void injectHidKey(uint8_t usage, uint8_t hidMods);

// Status for the pairing screen.
bool connected();
bool connecting();
std::string connectedName();

}  // namespace blekbd
