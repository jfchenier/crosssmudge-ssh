#pragma once

#include <string>

// One device-wide text clipboard, shared by the SSH Terminal and Lua apps.
// It lives in /.crosssmudge/clipboard.txt so it survives sleep and can be
// filled from outside (USB drive, web file manager, serial file transfer).
namespace clipboard {

constexpr size_t kMaxBytes = 16384;

// Current text, read from the SD card each time so outside edits show up.
std::string get();
// Replace the text (cut to kMaxBytes on a UTF-8 boundary) and save it.
bool set(const std::string& text);

}  // namespace clipboard
