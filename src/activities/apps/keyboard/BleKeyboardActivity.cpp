#include "BleKeyboardActivity.h"

#include <I18n.h>
#include <KeyInput.h>
#include <Logging.h>

#include <algorithm>

#include "components/UITheme.h"
#include "fontIds.h"
#include "input/BleKeyboardService.h"

#if defined(FREEINK_CAP_BLE_HID_HOST) && FREEINK_CAP_BLE_HID_HOST && !defined(SIMULATOR)
#define CROSSSMUDGE_BLE_KEYBOARD 1
#include <BleKeyboardHost.h>
#else
#define CROSSSMUDGE_BLE_KEYBOARD 0
#endif

namespace {

constexpr uint32_t kScanMs = 15000;
constexpr unsigned long kStatePollMs = 500;
constexpr size_t kTypedMax = 120;

void popLastUtf8(std::string& s) {
  while (!s.empty()) {
    const auto c = static_cast<unsigned char>(s.back());
    s.pop_back();
    if ((c & 0xC0) != 0x80) break;
  }
}

}  // namespace

BleKeyboardActivity::BleKeyboardActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : Activity("Bluetooth Keyboard", renderer, mappedInput) {}

void BleKeyboardActivity::onEnter() {
  Activity::onEnter();
  blekbd::setPairingScreenOpen(true);
  keyinput::setCaptureEnabled(true);
  buildRows();
  requestUpdate();
}

void BleKeyboardActivity::onExit() {
#if CROSSSMUDGE_BLE_KEYBOARD
  if (BleHid.isRunning() && BleHid.isScanning()) BleHid.stopScan();
#endif
  keyinput::setCaptureEnabled(false);
  blekbd::setPairingScreenOpen(false);
  Activity::onExit();
}

void BleKeyboardActivity::buildRows() {
  rows_.clear();
  if (mode_ == Mode::Main) {
    rows_.push_back({Row::Kind::Layout, "Layout: " + blekbd::layoutName() + "  (" + blekbd::layoutId() + ")", ""});
    rows_.push_back({Row::Kind::Pair, "Pair a keyboard", ""});
#if CROSSSMUDGE_BLE_KEYBOARD
    if (BleHid.isRunning()) {
      for (uint8_t i = 0; i < BleHid.pairedCount(); i++) {
        const auto& p = BleHid.paired(i);
        std::string label = std::string(p.name[0] ? p.name : p.addr);
        if (forgetArmedAddr_ == p.addr) label += "  - Confirm again to forget";
        rows_.push_back({Row::Kind::Paired, label, p.addr});
      }
    }
#endif
  } else {
    rows_.push_back({Row::Kind::Rescan, "Scan again", ""});
#if CROSSSMUDGE_BLE_KEYBOARD
    // Keyboards first, then other named devices; unnamed non-HID advertisers
    // (phones, beacons) are left out.
    for (int pass = 0; pass < 2; pass++) {
      for (uint8_t i = 0; i < BleHid.deviceCount(); i++) {
        const auto& d = BleHid.device(i);
        if ((pass == 0) != d.hid) continue;
        if (!d.hid && !d.hasName) continue;
        std::string label =
            std::string(d.name) + (d.hid ? "  [keyboard]" : "") + "  " + std::to_string(d.rssi) + " dBm";
        rows_.push_back({Row::Kind::Device, label, d.addr});
      }
    }
#endif
  }
  if (rows_.empty()) selected_ = 0;
  selected_ = std::min(selected_, static_cast<int>(rows_.size()) - 1);
  selected_ = std::max(selected_, 0);
}

void BleKeyboardActivity::cycleLayout(int dir) {
  const auto ids = blekbd::layoutIds();
  if (ids.empty()) return;
  auto it = std::find(ids.begin(), ids.end(), blekbd::layoutId());
  int idx = it == ids.end() ? 0 : static_cast<int>(it - ids.begin());
  const int n = static_cast<int>(ids.size());
  idx = ((idx + dir) % n + n) % n;
  std::string error;
  if (blekbd::setLayout(ids[static_cast<size_t>(idx)], &error)) {
    message_ = "Layout set to " + blekbd::layoutName() + ".";
  } else {
    message_ = "Layout error: " + error;
  }
  typed_.clear();
}

void BleKeyboardActivity::startScan() {
#if CROSSSMUDGE_BLE_KEYBOARD
  if (!BleHid.isRunning()) {
    message_ = "Bluetooth is starting, try again in a moment.";
    return;
  }
  BleHid.startScan(kScanMs);
  message_ = "Scanning. Put the keyboard in pairing mode.";
#else
  message_ = "Bluetooth is not in this build.";
#endif
}

void BleKeyboardActivity::loop() {
  int move = 0;
  bool confirm = false;
  bool back = false;
  bool typedChanged = false;

  keyinput::KeyEvent ev;
  while (keyinput::poll(ev)) {
    switch (ev.key) {
      case keyinput::Key::Up:
        move--;
        break;
      case keyinput::Key::Down:
        move++;
        break;
      case keyinput::Key::Enter:
        confirm = true;
        break;
      case keyinput::Key::Escape:
        back = true;
        break;
      case keyinput::Key::Backspace:
        popLastUtf8(typed_);
        typedChanged = true;
        break;
      case keyinput::Key::Char:
        if (ev.modifiers & keyinput::MOD_CTRL) break;
        if (typed_.size() < kTypedMax) {
          char utf8[5];
          typed_.append(utf8, static_cast<size_t>(keyinput::encodeUtf8(ev.codepoint, utf8)));
        } else {
          typed_.clear();
        }
        typedChanged = true;
        break;
      default:
        break;
    }
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Up) ||
      mappedInput.wasReleased(MappedInputManager::Button::Left) ||
      mappedInput.wasReleased(MappedInputManager::Button::PageBack))
    move--;
  if (mappedInput.wasReleased(MappedInputManager::Button::Down) ||
      mappedInput.wasReleased(MappedInputManager::Button::Right) ||
      mappedInput.wasReleased(MappedInputManager::Button::PageForward))
    move++;
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) confirm = true;
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) back = true;

  if (mode_ == Mode::Main) {
    loopMain(move, confirm, back);
  } else {
    loopScan(move, confirm, back);
  }
  if (typedChanged) requestUpdate();

  // The BLE state changes on its own (scan results, connect, passkey); redraw
  // when what the screen shows has changed.
  const unsigned long now = millis();
  if (now - lastPollMs_ >= kStatePollMs) {
    lastPollMs_ = now;
#if CROSSSMUDGE_BLE_KEYBOARD
    if (BleHid.isRunning()) {
      uint32_t passkey = 0;
      if (BleHid.takePairingPasskey(passkey)) {
        char buf[64];
        snprintf(buf, sizeof(buf), "Type %06lu on the keyboard, then Enter.", static_cast<unsigned long>(passkey));
        message_ = buf;
      }
      char failure[48];
      if (BleHid.takeConnectFailure(failure, sizeof(failure))) message_ = std::string("Could not connect: ") + failure;
      if (mode_ == Mode::Scan && BleHid.isConnected()) {
        message_ = std::string("Connected to ") + BleHid.connectedName() + ". Try typing below.";
        BleHid.stopScan();
        BleHid.releaseScanResults();
        mode_ = Mode::Main;
        selected_ = 0;
      }
    }
#endif
    const std::string sig = stateSignature();
    if (sig != lastSignature_) {
      lastSignature_ = sig;
      buildRows();
      requestUpdate();
    }
  }
}

void BleKeyboardActivity::loopMain(int move, bool confirm, bool back) {
  if (back) {
    finish();
    return;
  }
  const int count = static_cast<int>(rows_.size());
  if (move && count > 0) {
    selected_ = ((selected_ + move) % count + count) % count;
    forgetArmedAddr_.clear();
    buildRows();
    requestUpdate();
  }
  if (!confirm || count == 0) return;
  const Row row = rows_[static_cast<size_t>(selected_)];
  switch (row.kind) {
    case Row::Kind::Layout:
      cycleLayout(1);
      break;
    case Row::Kind::Pair:
      mode_ = Mode::Scan;
      selected_ = 0;
      forgetArmedAddr_.clear();
      startScan();
      break;
    case Row::Kind::Paired:
#if CROSSSMUDGE_BLE_KEYBOARD
      if (forgetArmedAddr_ == row.addr) {
        if (BleHid.isConnected()) BleHid.disconnect();
        BleHid.forget(row.addr.c_str());
        message_ = "Forgot " + row.label.substr(0, row.label.find("  -")) + ".";
        forgetArmedAddr_.clear();
      } else {
        forgetArmedAddr_ = row.addr;
      }
#endif
      break;
    default:
      break;
  }
  buildRows();
  requestUpdate();
}

void BleKeyboardActivity::loopScan(int move, bool confirm, bool back) {
  if (back) {
#if CROSSSMUDGE_BLE_KEYBOARD
    if (BleHid.isRunning() && BleHid.isScanning()) BleHid.stopScan();
#endif
    mode_ = Mode::Main;
    selected_ = 0;
    message_.clear();
    buildRows();
    requestUpdate();
    return;
  }
  const int count = static_cast<int>(rows_.size());
  if (move && count > 0) {
    selected_ = ((selected_ + move) % count + count) % count;
    requestUpdate();
  }
  if (!confirm || count == 0) return;
  const Row row = rows_[static_cast<size_t>(selected_)];
  if (row.kind == Row::Kind::Rescan) {
    startScan();
  } else if (row.kind == Row::Kind::Device) {
#if CROSSSMUDGE_BLE_KEYBOARD
    BleHid.stopScan();
    if (BleHid.connect(row.addr.c_str())) {
      message_ = "Connecting to " + row.label.substr(0, row.label.find("  ")) + "...";
    } else {
      message_ = "Could not start the connection.";
    }
#endif
  }
  requestUpdate();
}

std::string BleKeyboardActivity::stateSignature() const {
  std::string s = message_;
#if CROSSSMUDGE_BLE_KEYBOARD
  if (BleHid.isRunning()) {
    s += BleHid.isConnected() ? "C" : "c";
    s += BleHid.isConnecting() ? "N" : "n";
    s += BleHid.isScanning() ? "S" : "s";
    s += std::to_string(BleHid.pairedCount());
    if (mode_ == Mode::Scan) s += "/" + std::to_string(BleHid.deviceCount());
  } else {
    s += "off";
  }
#endif
  return s;
}

void BleKeyboardActivity::render(RenderLock&&) {
  const auto& m = UITheme::getInstance().getMetrics();
  const int w = renderer.getScreenWidth();
  const int h = renderer.getScreenHeight();
  renderer.clearScreen();

  std::string status;
  if (!blekbd::available()) {
    status = "USB serial only (no Bluetooth)";
  } else if (blekbd::connected()) {
    status = "Connected: " + blekbd::connectedName();
  } else if (blekbd::connecting()) {
    status = "Connecting...";
  } else if (!blekbd::radioOn()) {
    status = "Starting Bluetooth...";
  } else {
    status = mode_ == Mode::Scan ? "Scanning for keyboards" : "No keyboard connected";
  }
  GUI.drawHeader(renderer, Rect{0, m.topPadding, w, m.headerHeight},
                 mode_ == Mode::Scan ? "Pair a keyboard" : "Bluetooth Keyboard", status.c_str());

  const int lh = renderer.getLineHeight(UI_12_FONT_ID) + 16;
  int y = m.topPadding + m.headerHeight + 20;
  const int maxRows = std::max(1, (h - y - 220) / lh);
  const int first = std::max(0, std::min(selected_ - maxRows + 1, static_cast<int>(rows_.size()) - maxRows));
  for (int i = first; i < static_cast<int>(rows_.size()) && i < first + maxRows; i++) {
    const std::string label =
        renderer.truncatedText(UI_12_FONT_ID, rows_[static_cast<size_t>(i)].label.c_str(), w - 48);
    if (i == selected_) {
      renderer.fillRect(12, y - 6, w - 24, lh - 4, true);
      renderer.drawText(UI_12_FONT_ID, 24, y, label.c_str(), false);
    } else {
      renderer.drawText(UI_12_FONT_ID, 24, y, label.c_str(), true);
    }
    y += lh;
  }

  y += 10;
  auto note = [&](const std::string& text) {
    for (const auto& line : renderer.wrappedText(SMALL_FONT_ID, text.c_str(), w - 48, 4)) {
      renderer.drawText(SMALL_FONT_ID, 24, y, line.c_str(), true);
      y += renderer.getLineHeight(SMALL_FONT_ID) + 2;
    }
    y += 6;
  };
  if (!message_.empty()) note(message_);
  if (mode_ == Mode::Main) {
    if (rows_.size() <= 2 && blekbd::available()) {
      note("Only Bluetooth LE keyboards work. Select the layout line to switch layouts.");
    }
    // Typing test: shows what the keyboard sends with the current layout.
    y += 4;
    renderer.drawText(SMALL_FONT_ID, 24, y, "Type here to test:", true);
    y += renderer.getLineHeight(SMALL_FONT_ID) + 6;
    renderer.drawRect(20, y - 6, w - 40, renderer.getLineHeight(UI_12_FONT_ID) + 12, true);
    const std::string shown = renderer.truncatedText(UI_12_FONT_ID, (typed_ + "_").c_str(), w - 60);
    renderer.drawText(UI_12_FONT_ID, 30, y, shown.c_str(), true);
  } else if (rows_.size() <= 1) {
    note("Nothing found yet. Keyboards usually pair after holding a Bluetooth or Fn key until a light blinks.");
  }

  const auto labels = mappedInput.mapLabels(tr(STR_BACK), tr(STR_SELECT), "Up", "Down");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  renderer.displayBuffer();
}
