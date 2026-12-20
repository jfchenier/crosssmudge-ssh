#ifdef SIMULATOR

#include "SimulatorKeyTest.h"

#include <HalDisplay.h>
#include <I18n.h>
#include <KeyInput.h>
#include <Logging.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

#include "GfxRenderer.h"
#include "MappedInputManager.h"
#include "activities/ActivityManager.h"
#include "activities/apps/lua/LuaAppActivity.h"
#include "activities/apps/ssh/SshTerminalActivity.h"

extern GfxRenderer renderer;
extern MappedInputManager mappedInputManager;

namespace {

// What a phone terminal would send: text with accents, CRLF, an arrow key,
// Backspace, Ctrl+C, a lone Escape and a function key.
constexpr char kTypedBytes[] =
    "Bonjour \xC3\xA9t\xC3\xA9 !\r\n"
    "ls -la\x7F\x7F\x7Fl\r"
    "\x1b[A\x03\x1b[1;5C\x1bOP";

enum class Step { Open, Type, Settle, Dump, Done };

Step step = Step::Open;
int frames = 0;
std::string script;   // bytes still to type
bool scriptLoaded = false;

// CROSSSMUDGE_SIMULATOR_KEYTEST_TYPE overrides the typed bytes. "\r" and
// "\e" stand for CR and ESC, and "|" pauses 15 frames so the screen can
// react between steps.
void loadScript() {
  scriptLoaded = true;
  const char* custom = std::getenv("CROSSSMUDGE_SIMULATOR_KEYTEST_TYPE");
  if (!custom) {
    script.assign(kTypedBytes, sizeof(kTypedBytes) - 1);
    return;
  }
  for (const char* p = custom; *p; p++) {
    if (p[0] == '\\' && p[1] == 'r') {
      script += '\r';
      p++;
    } else if (p[0] == '\\' && p[1] == 'e') {
      script += '\x1b';
      p++;
    } else {
      script += *p;
    }
  }
}

bool writePgm(const char* path) {
  const uint8_t* fb = display.getFrameBuffer();
  const int w = display.getDisplayWidth();
  const int h = display.getDisplayHeight();
  const int wb = display.getDisplayWidthBytes();
  FILE* f = std::fopen(path, "wb");
  if (!f) return false;
  std::fprintf(f, "P5\n%d %d\n255\n", w, h);
  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      const bool white = (fb[y * wb + x / 8] >> (7 - (x % 8))) & 1;
      std::fputc(white ? 255 : 0, f);
    }
  }
  std::fclose(f);
  return true;
}

}  // namespace

void runSimulatorKeyTestTick() {
  const char* appDir = std::getenv("CROSSSMUDGE_SIMULATOR_KEYTEST_APP");
  if (!appDir || step == Step::Done) return;

  if (frames > 0) {
    frames--;
    return;
  }

  switch (step) {
    case Step::Open:
      LOG_INF("KEYTEST", "Opening %s", appDir);
      if (std::strcmp(appDir, "ssh") == 0) {
        activityManager.replaceActivity(std::make_unique<SshTerminalActivity>(renderer, mappedInputManager));
      } else {
        activityManager.replaceActivity(
            std::make_unique<LuaAppActivity>(renderer, mappedInputManager, appDir, "Simulator test", "main.lua"));
      }
      step = Step::Type;
      frames = 5;
      break;

    case Step::Type:
      if (!keyinput::captureEnabled() && !std::getenv("CROSSSMUDGE_SIMULATOR_KEYTEST_WAIT_FRAMES")) {
        LOG_ERR("KEYTEST", "Capture is off: app lacks the keyboard permission or failed to start");
        std::_Exit(3);
      }
      if (!scriptLoaded) loadScript();
      while (!script.empty()) {
        if (!keyinput::hasRoom()) return;  // same back-pressure as the USB serial reader
        const char c = script.front();
        script.erase(script.begin());
        if (c == '|') {
          frames = 15;
          return;
        }
        keyinput::feedSerial(static_cast<uint8_t>(c), 0);
      }
      step = Step::Settle;
      // Lets the ESC timeout and the app's loop drain the queue; network
      // tests ask for more frames so a request can finish.
      frames = 10;
      if (const char* wait = std::getenv("CROSSSMUDGE_SIMULATOR_KEYTEST_WAIT_FRAMES")) frames = std::atoi(wait);
      break;

    case Step::Settle:
      keyinput::tick(1000);
      activityManager.requestUpdateAndWait();
      step = Step::Dump;
      frames = 3;
      break;

    case Step::Dump: {
      const char* out = std::getenv("CROSSSMUDGE_SIMULATOR_KEYTEST_OUT");
      if (out && !writePgm(out)) {
        LOG_ERR("KEYTEST", "Could not write %s", out);
        std::_Exit(4);
      }
      LOG_INF("KEYTEST", "Key test finished");
      step = Step::Done;
      std::_Exit(0);
    }

    case Step::Done:
      break;
  }
}

#endif
