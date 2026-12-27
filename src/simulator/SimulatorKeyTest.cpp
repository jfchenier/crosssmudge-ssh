#ifdef SIMULATOR

#include "SimulatorKeyTest.h"

#include <HalDisplay.h>
#include <I18n.h>
#include <KeyInput.h>
#include <Logging.h>
#include <SDL.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

#include "GfxRenderer.h"
#include "MappedInputManager.h"
#include "activities/ActivityManager.h"
#include "activities/apps/keyboard/BleKeyboardActivity.h"
#include "activities/apps/lua/AppPermissions.h"
#include "activities/apps/lua/LuaAppActivity.h"
#include "activities/apps/ssh/SshTerminalActivity.h"
#include "activities/reader/EpubReaderChapterSelectionActivity.h"
#include "input/BleKeyboardService.h"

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
std::string script;  // bytes still to type
bool scriptLoaded = false;
std::string hidScript;  // remaining HID presses
bool hidLoaded = false;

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

// CROSSSMUDGE_SIMULATOR_KEYTEST_BUTTONS="down ok wait:60 shot:/tmp/a.pgm back"
// presses the reader's buttons one after the other, waits frames, and writes
// the screen to a file along the way.
std::string buttonScript;
bool buttonsLoaded = false;
SDL_Scancode heldButton = SDL_SCANCODE_UNKNOWN;

void pushButtonEvent(uint32_t type, SDL_Scancode code) {
  SDL_Event e = {};
  e.type = type;
  e.key.keysym.scancode = code;
  SDL_PushEvent(&e);
}

SDL_Scancode buttonScancodeFor(const std::string& name) {
  if (name == "back") return SDL_SCANCODE_ESCAPE;
  if (name == "ok") return SDL_SCANCODE_RETURN;
  if (name == "left") return SDL_SCANCODE_LEFT;
  if (name == "right") return SDL_SCANCODE_RIGHT;
  if (name == "up") return SDL_SCANCODE_UP;
  if (name == "down") return SDL_SCANCODE_DOWN;
  return SDL_SCANCODE_UNKNOWN;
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

// Runs one step of the button script. Returns false once it is finished.
bool runButtonStep() {
  if (!buttonsLoaded) {
    buttonsLoaded = true;
    if (const char* buttons = std::getenv("CROSSSMUDGE_SIMULATOR_KEYTEST_BUTTONS")) buttonScript = buttons;
  }
  if (heldButton != SDL_SCANCODE_UNKNOWN) {
    pushButtonEvent(SDL_KEYUP, heldButton);
    heldButton = SDL_SCANCODE_UNKNOWN;
    frames = 8;
    return true;
  }
  const size_t start = buttonScript.find_first_not_of(' ');
  if (start == std::string::npos) return false;
  const size_t end = std::min(buttonScript.find(' ', start), buttonScript.size());
  const std::string word = buttonScript.substr(start, end - start);
  buttonScript.erase(0, end);
  if (word.rfind("wait:", 0) == 0) {
    frames = std::atoi(word.c_str() + 5);
  } else if (word.rfind("shot:", 0) == 0) {
    activityManager.requestUpdateAndWait();
    if (!writePgm(word.c_str() + 5)) LOG_ERR("KEYTEST", "Could not write %s", word.c_str() + 5);
  } else {
    heldButton = buttonScancodeFor(word);
    if (heldButton == SDL_SCANCODE_UNKNOWN) {
      LOG_ERR("KEYTEST", "Unknown button %s", word.c_str());
      std::_Exit(5);
    }
    pushButtonEvent(SDL_KEYDOWN, heldButton);
    frames = 2;
  }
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
      if (const char* layout = std::getenv("CROSSSMUDGE_SIMULATOR_KEYTEST_LAYOUT")) {
        std::string error;
        if (!blekbd::setLayout(layout, &error)) LOG_ERR("KEYTEST", "Layout %s: %s", layout, error.c_str());
      }
      if (std::strcmp(appDir, "ssh") == 0) {
        activityManager.replaceActivity(std::make_unique<SshTerminalActivity>(renderer, mappedInputManager));
      } else if (std::strcmp(appDir, "blekbd") == 0) {
        activityManager.replaceActivity(std::make_unique<BleKeyboardActivity>(renderer, mappedInputManager));
      } else if (std::strncmp(appDir, "chapters:", 9) == 0) {
        // "chapters:/book.epub[@spine]" opens that book's chapter list.
        std::string path = appDir + 9;
        int spine = 0;
        if (const size_t at = path.rfind('@'); at != std::string::npos) {
          spine = std::atoi(path.c_str() + at + 1);
          path.resize(at);
        }
        auto epub = std::make_shared<Epub>(path, "/.crosspoint");
        epub->setupCacheDir();
        if (!epub->load()) LOG_ERR("KEYTEST", "Could not load %s", path.c_str());
        // The list now takes the current TOC entry rather than a spine index.
        const int tocIndex = epub->getTocIndexForSpineIndex(spine);
        activityManager.replaceActivity(
            std::make_unique<EpubReaderChapterSelectionActivity>(renderer, mappedInputManager, epub, path, tocIndex));
      } else if (std::strcmp(appDir, "paper") == 0) {
        // Same entry point as Home's "Today's Paper".
        activityManager.goToDailyPaper();
      } else if (std::strcmp(appDir, "home") == 0) {
        activityManager.goHome();
      } else {
        // Tests answer the permission prompt up front, unless
        // CROSSSMUDGE_SIMULATOR_KEYTEST_ASK is set to test the prompt itself.
        if (!std::getenv("CROSSSMUDGE_SIMULATOR_KEYTEST_ASK")) {
          const char* slash = std::strrchr(appDir, '/');
          app_permissions::allow(slash ? slash + 1 : appDir, {"keyboard", "network", "clipboard"});
        }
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
      if (runButtonStep()) return;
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
      // CROSSSMUDGE_SIMULATOR_KEYTEST_HID="2F:00 08:00 | 28:00" presses HID
      // usages (hex usage:modifiers) through the BLE keyboard layout code;
      // "|" pauses 15 frames.
      if (!hidLoaded) {
        hidLoaded = true;
        if (const char* hid = std::getenv("CROSSSMUDGE_SIMULATOR_KEYTEST_HID")) hidScript = hid;
      }
      while (!hidScript.empty()) {
        if (!keyinput::hasRoom()) return;
        size_t start = hidScript.find_first_not_of(' ');
        if (start == std::string::npos) {
          hidScript.clear();
          break;
        }
        if (hidScript[start] == '|') {
          hidScript.erase(0, start + 1);
          frames = 15;
          return;
        }
        unsigned usage = 0;
        unsigned mods = 0;
        int used = 0;
        if (std::sscanf(hidScript.c_str() + start, "%x:%x%n", &usage, &mods, &used) != 2) {
          hidScript.clear();
          break;
        }
        hidScript.erase(0, start + static_cast<size_t>(used));
        blekbd::injectHidKey(static_cast<uint8_t>(usage), static_cast<uint8_t>(mods));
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
