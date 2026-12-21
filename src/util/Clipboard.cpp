#include "util/Clipboard.h"

#include <HalStorage.h>
#include <Logging.h>

namespace clipboard {

namespace {

constexpr const char* kDir = "/.crosssmudge";
constexpr const char* kPath = "/.crosssmudge/clipboard.txt";

}  // namespace

std::string get() {
  if (!Storage.exists(kPath)) return "";
  const String text = Storage.readFile(kPath);
  std::string out(text.c_str(), text.length());
  if (out.size() > kMaxBytes) out.resize(kMaxBytes);
  return out;
}

bool set(const std::string& text) {
  std::string t = text;
  if (t.size() > kMaxBytes) {
    size_t cut = kMaxBytes;
    // Don't split a UTF-8 sequence.
    while (cut > 0 && (static_cast<unsigned char>(t[cut]) & 0xC0) == 0x80) cut--;
    t.resize(cut);
  }
  Storage.ensureDirectoryExists(kDir);
  if (!Storage.writeFile(kPath, String(t.c_str()))) {
    LOG_ERR("CLIP", "Could not save %s", kPath);
    return false;
  }
  return true;
}

}  // namespace clipboard
