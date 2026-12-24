#include "SshTerminalActivity.h"

#include <FontCacheManager.h>
#include <HalStorage.h>
#include <I18n.h>
#include <KeyEncoder.h>
#include <KeyInput.h>
#include <KeyVault.h>
#include <Logging.h>
#include <SdCardFont.h>
#if !defined(SIMULATOR)
#include <WiFi.h>
#include <esp_wifi.h>
#endif

#include <algorithm>

#include "SshKeyStore.h"
#include "activities/network/WifiSelectionActivity.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "input/BleKeyboardService.h"
#include "network/WifiUtils.h"
#include "util/Clipboard.h"
#include "util/MemoryStats.h"
#if CROSSSMUDGE_APP_CAP_SSH
#include "SshBackend.h"
#endif

namespace {

constexpr unsigned long kMinRenderIntervalMs = 40;
// A program's output comes in pieces: wait for a short silence so that a typed
// line and its result share one e-ink update, but not for long.
constexpr unsigned long kOutputSettleMs = 25;
constexpr unsigned long kOutputSettleMaxMs = 100;
constexpr size_t kOutputPerPass = 4096;
// Fast updates before a ghost-clearing full refresh. It flashes and takes
// seconds, so it waits for a pause, unless output never stops.
constexpr int kFullRefreshEvery = 40;
constexpr int kFullRefreshForced = 200;
constexpr unsigned long kFullRefreshIdleMs = 2000;
constexpr unsigned long kDisconnectArmMs = 3000;
constexpr int kScrollStep = 5;
constexpr int kStatusBarPad = 4;
constexpr int kEdgePad = 4;  // past the panel's viewable margin, so the bezel hides nothing
constexpr unsigned long kLongPressMs = 700;

bool isCtrlShift(const keyinput::KeyEvent& ev, char letter) {
  constexpr uint8_t want = keyinput::MOD_CTRL | keyinput::MOD_SHIFT;
  return ev.key == keyinput::Key::Char && (ev.modifiers & want) == want &&
         (ev.codepoint == static_cast<uint32_t>(letter) || ev.codepoint == static_cast<uint32_t>(letter - 'a' + 'A'));
}

// Monospace terminal fonts, one per text size. scripts/build-terminal-font.sh
// makes them (JetBrains Mono Nerd Font Mono by default; Small is sized for 80
// columns in landscape); any other Nerd Font converted the same way can
// replace them without a rebuild. They sit outside /.fonts so they are not
// offered as reader fonts. A missing size falls back to Small.
constexpr const char* kTerminalFontPaths[TerminalPrefs::kTextSizes] = {"/.crosssmudge/fonts/terminal.cpfont",
                                                                       "/.crosssmudge/fonts/terminal-medium.cpfont",
                                                                       "/.crosssmudge/fonts/terminal-large.cpfont"};

GfxRenderer::Orientation toRendererOrientation(TerminalPrefs::Orientation o) {
  switch (o) {
    case TerminalPrefs::Orientation::LandscapeFlipped:
      return GfxRenderer::Orientation::LandscapeClockwise;
    case TerminalPrefs::Orientation::Portrait:
      return GfxRenderer::Orientation::Portrait;
    case TerminalPrefs::Orientation::PortraitFlipped:
      return GfxRenderer::Orientation::PortraitInverted;
    case TerminalPrefs::Orientation::Landscape:
    default:
      return GfxRenderer::Orientation::LandscapeCounterClockwise;
  }
}

// Ctrl+Shift with a key that has no letter ("+", "-"): the keyboard may report
// either the shifted or the plain character.
bool isCtrlShiftKey(const keyinput::KeyEvent& ev, char plain, char shifted) {
  constexpr uint8_t want = keyinput::MOD_CTRL | keyinput::MOD_SHIFT;
  return ev.key == keyinput::Key::Char && (ev.modifiers & want) == want &&
         (ev.codepoint == static_cast<uint32_t>(plain) || ev.codepoint == static_cast<uint32_t>(shifted));
}
constexpr int kTerminalFontId = 0x7E57F047;  // fixed id, distinct from the generated built-in ids

// Power saving delays every reply from the server until the radio's next
// wake-up. It stays on while Bluetooth runs: they share the radio, and that
// combination has not been tried on a device.
void setWifiPowerSave(const bool on) {
#if !defined(SIMULATOR)
  if (WiFi.getMode() == WIFI_MODE_NULL || (!on && blekbd::radioOn())) return;
  esp_wifi_set_ps(on ? WIFI_PS_MIN_MODEM : WIFI_PS_NONE);
#else
  (void)on;
#endif
}

bool isSshAvailable() {
#if CROSSSMUDGE_APP_CAP_SSH
  return true;
#else
  return false;
#endif
}

}  // namespace

SshTerminalActivity::SshTerminalActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : Activity("SSH Terminal", renderer, mappedInput) {}

SshTerminalActivity::~SshTerminalActivity() = default;

void SshTerminalActivity::onEnter() {
  Activity::onEnter();
  initialOrientation_ = renderer.getOrientation();
  prefs_ = SshFiles::loadTerminalPrefs();
  keyinput::setCaptureEnabled(true);
  reloadProfiles();
  requestUpdate();
}

void SshTerminalActivity::onExit() {
  endSession();
  SshKeyStore::lock();  // the decrypted key never outlives the SSH Terminal
  keyvault::wipe(passInput_);
  keyvault::wipe(passOld_);
  keyvault::wipe(passNew_);
  unloadTerminalFont();
  keyinput::setCaptureEnabled(false);
  renderer.setOrientation(initialOrientation_);
#if !defined(SIMULATOR)
  if (usedWifi_ && WiFi.getMode() != WIFI_MODE_NULL) {
    WiFi.disconnect(false);
    delay(30);
    WiFi.mode(WIFI_OFF);
  }
#endif
  Activity::onExit();
}

void SshTerminalActivity::reloadProfiles() {
  listError_.clear();
  profiles_ = SshFiles::loadProfiles(&listError_);
#ifdef SIMULATOR
  if (profiles_.empty()) profiles_.push_back(SshProfile{"Local echo test", "localhost", 22, "demo"});
#endif
  selected_ = std::clamp(selected_, 0, static_cast<int>(profiles_.size()) + kExtraRows - 1);
}

void SshTerminalActivity::connect(const SshProfile& profile, const std::string& password) {
  {
    const NestedRenderLock lock;
    active_ = profile;
  }
  // The device key needs a passphrase: make one with a new key, or unlock it.
  if (password.empty()) {
    const auto keyState = SshKeyStore::state();
    if (keyState == SshKeyStore::State::None) {
      askPassphrase(PassPurpose::Create, true);
      return;
    }
    if (keyState == SshKeyStore::State::Encrypted && !SshKeyStore::isUnlocked()) {
      askPassphrase(PassPurpose::Unlock, true);
      return;
    }
  }
#if !defined(SIMULATOR)
  if (!hasActiveStationWifiConnection()) {
    usedWifi_ = true;
    const std::string pw = password;
    startActivityForResult(std::make_unique<WifiSelectionActivity>(renderer, mappedInput),
                           [this, pw](const ActivityResult&) {
                             if (hasActiveStationWifiConnection()) {
                               startSession(active_, pw);
                             } else {
                               const NestedRenderLock lock;
                               lastStatus_ = "Wi-Fi is not connected";
                               mode_ = Mode::List;
                             }
                           });
    return;
  }
#endif
  startSession(profile, password);
}

void SshTerminalActivity::startSession(const SshProfile& profile, const std::string& password) {
  const NestedRenderLock renderLock;
  renderer.setOrientation(toRendererOrientation(prefs_.orientation));
  layoutTerminal(false);

#if CROSSSMUDGE_APP_CAP_SSH
  const std::string known =
      Storage.exists(SshFiles::kKnownHosts) ? std::string(Storage.readFile(SshFiles::kKnownHosts).c_str()) : "";
  backend_ = std::make_shared<SshBackend>(profile, password, SshKeyStore::unlockedKey(), known, screen_->cols(),
                                          screen_->rows());
#else
  (void)profile;
  (void)password;
  backend_ = std::make_shared<EchoBackend>();
#endif
  {
    std::lock_guard<std::mutex> lock(screenMutex_);
    screen_->setReply([this](const std::string& reply) {
      if (backend_) backend_->send(reply);
    });
    // Called inside write(), with screenMutex_ held: just keep the text.
    screen_->setClipboardHandler([this](const std::string& text) {
      oscClip_ = text;
      oscClipPending_ = true;
    });
  }
  mode_ = Mode::Terminal;
  copyMode_ = false;
  fullRefreshNext_ = true;
  backend_->start();
  requestUpdate();
}

void SshTerminalActivity::endSession() {
  if (!backend_) return;
  backend_->stop();
  setWifiPowerSave(true);
  const std::weak_ptr<TermBackend> session = backend_;
  {
    const NestedRenderLock lock;
    backend_.reset();
    shown_.pixels.reset();
  }
  // Let an open session log out before the caller turns Wi-Fi off. A connect
  // that is still blocked is not waited for: its task frees the session.
  for (int i = 0; i < 50 && !session.expired(); i++) delay(10);
}

bool SshTerminalActivity::loadTerminalFont() {
  int size = static_cast<int>(prefs_.textSize);
  if (!Storage.exists(kTerminalFontPaths[size])) {
    if (size != 0) setNotice(std::string(kTerminalFontPaths[size]) + " is not on the SD card");
    size = 0;
  }
  const char* path = kTerminalFontPaths[size];
  if (termFont_ && termFontPath_ == path) return true;
  unloadTerminalFont();
  if (renderer.getFontMap().count(kTerminalFontId) != 0) return false;
  if (!Storage.exists(path)) return false;
  auto* font = new (std::nothrow) SdCardFont();
  if (!font) return false;
  if (!font->load(path)) {
    LOG_ERR("SSH", "Terminal font %s failed to load", path);
    delete font;
    return false;
  }
  renderer.registerSdCardFont(kTerminalFontId, font);
  renderer.insertFont(kTerminalFontId, EpdFontFamily(font->getEpdFont(0), font->getEpdFont(1), font->getEpdFont(2),
                                                     font->getEpdFont(3)));
  termFont_ = font;
  termFontId_ = kTerminalFontId;
  termFontPath_ = path;
  LOG_INF("SSH", "Terminal font %s", path);
  return true;
}

void SshTerminalActivity::unloadTerminalFont() {
  if (!termFont_) return;
  if (fontId_ == termFontId_) fontId_ = SMALL_FONT_ID;
  renderer.removeFont(termFontId_);  // also drops it from the SD font map
  delete termFont_;
  termFont_ = nullptr;
  termFontId_ = 0;
  termFontPath_.clear();
}

void SshTerminalActivity::changeDisplay() {
  SshFiles::saveTerminalPrefs(prefs_);
  {
    const NestedRenderLock lock;  // the render task must not draw while the grid and font change
    renderer.setOrientation(toRendererOrientation(prefs_.orientation));
    layoutTerminal(true);
  }
  int cols, rows;
  {
    std::lock_guard<std::mutex> lock(screenMutex_);
    cols = screen_->cols();
    rows = screen_->rows();
  }
  if (backend_) backend_->resize(cols, rows);
  fullRefreshNext_ = true;
  if (notice_.empty()) {
    setNotice(std::string(TerminalPrefs::label(prefs_.orientation)) + ", " + TerminalPrefs::label(prefs_.textSize) +
              " text: " + std::to_string(cols) + "x" + std::to_string(rows));
  }
}

void SshTerminalActivity::layoutTerminal(bool keepContents) {
  fontId_ = SMALL_FONT_ID;
  if (loadTerminalFont()) {
    // Metrics come from the SD file, so warm the digit before measuring.
    renderer.ensureSdCardFontReady(termFontId_, "0");
    if (renderer.getTextWidth(termFontId_, "0") > 0) {
      fontId_ = termFontId_;
    } else {
      unloadTerminalFont();
    }
  }
  // With the built-in proportional font, glyphs are centred in fixed cells as
  // wide as a digit. That gives 80 columns in landscape; the few wider glyphs
  // (M, W, @) overlap their neighbours by a pixel or two. A monospace SD font
  // fills its cells exactly, Nerd Font icons included.
  cellW_ = std::max(1, renderer.getTextWidth(fontId_, "0"));
  cellH_ = std::max(1, renderer.getLineHeight(fontId_));

  // Keep clear of the panel edge the bezel covers, then centre the grid in
  // what is left.
  int top, right, bottom, left;
  renderer.getOrientedViewableTRBL(&top, &right, &bottom, &left);
  top += kEdgePad;
  right += kEdgePad;
  bottom += kEdgePad;
  left += kEdgePad;
  if (prefs_.buttonHints) {
    // The hints sit along the panel's physical bottom edge (the front
    // buttons), whichever way the screen is turned.
    const int hints = UITheme::getInstance().getMetrics().buttonHintsHeight + 2;
    switch (renderer.getOrientation()) {
      case GfxRenderer::Orientation::Portrait:
        bottom += hints;
        break;
      case GfxRenderer::Orientation::PortraitInverted:
        top += hints;
        break;
      case GfxRenderer::Orientation::LandscapeClockwise:
        left += hints;
        break;
      case GfxRenderer::Orientation::LandscapeCounterClockwise:
        right += hints;
        break;
    }
  }
  const int width = renderer.getScreenWidth() - left - right;
  const int cols = std::max(20, width / cellW_);
  originX_ = left + std::max(0, (width - cols * cellW_) / 2);
  statusY_ = top;
  originY_ = top + cellH_ + kStatusBarPad * 2;
  bottomInset_ = bottom;
  const int rows = std::max(5, (renderer.getScreenHeight() - bottom - originY_) / cellH_);
  std::lock_guard<std::mutex> lock(screenMutex_);
  if (!screen_) {
    screen_ = std::make_unique<term::TermScreen>(cols, rows, 300);
  } else {
    if (!keepContents) screen_->reset();
    screen_->resize(cols, rows);
  }
  LOG_INF("SSH", "Terminal %dx%d, cell %dx%d", cols, rows, cellW_, cellH_);
}

void SshTerminalActivity::loop() {
  switch (mode_) {
    case Mode::List:
      loopList();
      break;
    case Mode::ShowKey:
      loopShowKey();
      break;
    case Mode::Password:
      loopPassword();
      break;
    case Mode::Passphrase:
      loopPassphrase();
      break;
    case Mode::Terminal:
      loopTerminal();
      break;
  }
}

void SshTerminalActivity::loopList() {
  SshKeyStore::lockIfIdle();
  const int count = static_cast<int>(profiles_.size()) + kExtraRows;
  int move = 0;
  bool open = false;
  bool back = false;

  keyinput::KeyEvent ev;
  while (keyinput::poll(ev)) {
    if (ev.key == keyinput::Key::Up) move--;
    if (ev.key == keyinput::Key::Down) move++;
    if (ev.key == keyinput::Key::Enter) open = true;
    if (ev.key == keyinput::Key::Escape) back = true;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Up) ||
      mappedInput.wasReleased(MappedInputManager::Button::Left) ||
      mappedInput.wasReleased(MappedInputManager::Button::PageBack))
    move--;
  if (mappedInput.wasReleased(MappedInputManager::Button::Down) ||
      mappedInput.wasReleased(MappedInputManager::Button::Right) ||
      mappedInput.wasReleased(MappedInputManager::Button::PageForward))
    move++;
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) open = true;
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) back = true;

  if (back) {
    finish();
    return;
  }
  if (move) {
    selected_ = (selected_ + move % count + count) % count;
    requestUpdate();
  }
  if (!open) return;

  const int n = static_cast<int>(profiles_.size());
  if (selected_ >= n + 1) {
    if (selected_ == n + 3) {
      prefs_.buttonHints = !prefs_.buttonHints;
    } else if (selected_ == n + 1) {
      prefs_.orientation = static_cast<TerminalPrefs::Orientation>((static_cast<int>(prefs_.orientation) + 1) %
                                                                   TerminalPrefs::kOrientations);
    } else {
      prefs_.textSize =
          static_cast<TerminalPrefs::TextSize>((static_cast<int>(prefs_.textSize) + 1) % TerminalPrefs::kTextSizes);
    }
    SshFiles::saveTerminalPrefs(prefs_);
    requestUpdate();
    return;
  }
  if (selected_ == n) {
    if (SshKeyStore::state() == SshKeyStore::State::None) {
      askPassphrase(PassPurpose::Create, false);
    } else {
      showDeviceKey();
    }
    return;
  }
  {
    const NestedRenderLock lock;
    lastStatus_.clear();
  }
  connect(profiles_[static_cast<size_t>(selected_)], "");
}

void SshTerminalActivity::showDeviceKey() {
  const NestedRenderLock lock;
  publicKey_ = SshKeyStore::publicKeyLine();
  if (publicKey_.empty()) publicKey_ = "The device key could not be read.";
  mode_ = Mode::ShowKey;
  requestUpdate();
}

void SshTerminalActivity::loopShowKey() {
  keyinput::KeyEvent ev;
  bool back = false;
  bool passphrase = false;
  while (keyinput::poll(ev)) {
    if (ev.key == keyinput::Key::Escape) back = true;
    if (ev.key == keyinput::Key::Enter) passphrase = true;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) back = true;
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) passphrase = true;
  if (back) {
    const NestedRenderLock lock;
    mode_ = Mode::List;
    requestUpdate();
  } else if (passphrase) {
    const bool plain = SshKeyStore::state() == SshKeyStore::State::Plain;
    askPassphrase(plain ? PassPurpose::Protect : PassPurpose::Change, false);
  }
}

void SshTerminalActivity::askPassphrase(PassPurpose purpose, bool connectAfter) {
  const NestedRenderLock lock;
  passPurpose_ = purpose;
  passConnectAfter_ = connectAfter;
  passStep_ = purpose == PassPurpose::Unlock   ? PassStep::Unlock
              : purpose == PassPurpose::Change ? PassStep::Old
                                               : PassStep::New;
  keyvault::wipe(passInput_);
  keyvault::wipe(passOld_);
  keyvault::wipe(passNew_);
  passMessage_.clear();
  passBusySince_ = 0;
  mode_ = Mode::Passphrase;
  requestUpdate();
}

void SshTerminalActivity::leavePassphrase() {
  const NestedRenderLock lock;
  keyvault::wipe(passInput_);
  keyvault::wipe(passOld_);
  keyvault::wipe(passNew_);
  passBusySince_ = 0;
  mode_ = Mode::List;
  requestUpdate();
}

void SshTerminalActivity::loopPassphrase() {
  if (passBusySince_ != 0) {
    // Let "Working..." reach the screen before the ~1 s key derivation.
    if (millis() - passBusySince_ >= 600) submitPassphrase();
    return;
  }
  keyinput::KeyEvent ev;
  bool changed = false;
  while (keyinput::poll(ev)) {
    const NestedRenderLock lock;
    if (ev.key == keyinput::Key::Enter) {
      if (passStep_ == PassStep::New && passInput_.size() < SshKeyStore::kMinPassphrase) {
        passMessage_ = "Use at least " + std::to_string(SshKeyStore::kMinPassphrase) + " characters.";
        keyvault::wipe(passInput_);
        changed = true;
        continue;
      }
      if (passStep_ == PassStep::New) {
        passNew_ = passInput_;
        keyvault::wipe(passInput_);
        passStep_ = PassStep::Confirm;
        passMessage_.clear();
        requestUpdate();
        return;
      }
      passBusySince_ = millis();
      if (passBusySince_ == 0) passBusySince_ = 1;
      requestUpdate();
      return;
    }
    if (ev.key == keyinput::Key::Escape) {
      leavePassphrase();
      return;
    }
    if (ev.key == keyinput::Key::Backspace && !passInput_.empty()) {
      passInput_.pop_back();
      changed = true;
    } else if (ev.key == keyinput::Key::Char && !(ev.modifiers & keyinput::MOD_CTRL)) {
      char utf8[5];
      passInput_.append(utf8, static_cast<size_t>(keyinput::encodeUtf8(ev.codepoint, utf8)));
      changed = true;
    }
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    leavePassphrase();
    return;
  }
  if (changed) requestUpdate();
}

void SshTerminalActivity::submitPassphrase() {
  passBusySince_ = 0;
  auto unlockMessage = [](SshKeyStore::Unlock r) -> std::string {
    switch (r) {
      case SshKeyStore::Unlock::WrongPassphrase:
        return "Wrong passphrase. Try again.";
      case SshKeyStore::Unlock::Wait:
        return "Too many wrong tries. Wait " + std::to_string((SshKeyStore::retryWaitMs() + 999) / 1000) +
               " s, then try again.";
      case SshKeyStore::Unlock::Corrupt:
        return "The stored key is damaged and can't be used.";
      case SshKeyStore::Unlock::NoKey:
        return "There is no device key yet.";
      default:
        return "";
    }
  };

  if (passStep_ == PassStep::Unlock || passStep_ == PassStep::Old) {
    const auto r = SshKeyStore::unlock(passInput_);  // about a second: not under the lock
    const NestedRenderLock lock;
    if (r != SshKeyStore::Unlock::Ok) {
      keyvault::wipe(passInput_);
      passMessage_ = unlockMessage(r);
      requestUpdate();
      return;
    }
    if (passStep_ == PassStep::Old) {
      passOld_ = passInput_;
      keyvault::wipe(passInput_);
      passStep_ = PassStep::New;
      passMessage_.clear();
      requestUpdate();
      return;
    }
    keyvault::wipe(passInput_);
    if (passConnectAfter_) {
      mode_ = Mode::List;
      connect(active_, "");
    } else {
      leavePassphrase();
    }
    return;
  }

  // Confirm step: the two new entries must match.
  if (passInput_ != passNew_) {
    const NestedRenderLock lock;
    keyvault::wipe(passInput_);
    keyvault::wipe(passNew_);
    passStep_ = PassStep::New;
    passMessage_ = "The two entries were different. Type the new passphrase again.";
    requestUpdate();
    return;
  }
  std::string error;
  bool ok = false;
  if (passPurpose_ == PassPurpose::Create) {
    ok = SshKeyStore::create(passNew_, &error);
  } else if (passPurpose_ == PassPurpose::Protect) {
    ok = SshKeyStore::protect(passNew_, &error);
  } else {
    const auto r = SshKeyStore::change(passOld_, passNew_);
    ok = r == SshKeyStore::Unlock::Ok;
    if (!ok) error = unlockMessage(r);
  }
  const NestedRenderLock lock;
  keyvault::wipe(passInput_);
  keyvault::wipe(passOld_);
  keyvault::wipe(passNew_);
  if (!ok) {
    passMessage_ = error.empty() ? "Could not save the key." : error;
    passStep_ = passPurpose_ == PassPurpose::Change ? PassStep::Old : PassStep::New;
    requestUpdate();
    return;
  }
  if (passConnectAfter_) {
    mode_ = Mode::List;
    connect(active_, "");
  } else {
    showDeviceKey();
  }
}

void SshTerminalActivity::loopPassword() {
  keyinput::KeyEvent ev;
  bool changed = false;
  while (keyinput::poll(ev)) {
    const NestedRenderLock lock;
    if (ev.key == keyinput::Key::Enter) {
      const std::string pw = passwordInput_;
      std::fill(passwordInput_.begin(), passwordInput_.end(), '\0');
      passwordInput_.clear();
      connect(active_, pw);
      return;
    }
    if (ev.key == keyinput::Key::Escape) {
      passwordInput_.clear();
      mode_ = Mode::List;
      requestUpdate();
      return;
    }
    if (ev.key == keyinput::Key::Backspace && !passwordInput_.empty()) {
      passwordInput_.pop_back();
      changed = true;
    } else if (ev.key == keyinput::Key::Char && !(ev.modifiers & keyinput::MOD_CTRL)) {
      char utf8[5];
      passwordInput_.append(utf8, static_cast<size_t>(keyinput::encodeUtf8(ev.codepoint, utf8)));
      changed = true;
    }
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    const NestedRenderLock lock;
    passwordInput_.clear();
    mode_ = Mode::List;
    changed = true;
  }
  if (changed) requestUpdate();
}

void SshTerminalActivity::loopTerminal() {
  if (!backend_) {
    const NestedRenderLock lock;
    mode_ = Mode::List;
    renderer.setOrientation(initialOrientation_);
    requestUpdate();
    return;
  }

  bool dirty = false;
  SshKeyStore::touch();  // a session counts as use for the idle lock
  if (blekbd::capsLock() != capsShown_) {
    capsShown_ = blekbd::capsLock();
    dirty = true;
  }
  const auto state = backend_->state();
  if (state != loggedState_) {
    // Heap use at the points where the SSH session allocates or frees the most.
    if (state == TermBackend::State::Open) {
      logMemoryStats("SSH session open");
      setWifiPowerSave(false);
    }
    if (state == TermBackend::State::Closed) {
      logMemoryStats("SSH session closed");
      setWifiPowerSave(true);  // the banner can stay up for a long time
    }
    loggedState_ = state;
    dirty = true;  // the disconnected banner appears or goes away
  }

  // Remote output into the screen model, a piece per pass so that keys are
  // handled in between.
  backend_->takeOutput(output_, kOutputPerPass);
  if (!output_.empty()) {
    std::lock_guard<std::mutex> lock(screenMutex_);
    if (!copyMode_) screen_->resetView();  // keep the view still while selecting
    screen_->write(output_);
    lastOutputMs_ = lastActivityMs_ = millis();
    dirty = true;
  }
  if (oscClipPending_) {
    std::string text;
    {
      std::lock_guard<std::mutex> lock(screenMutex_);
      text.swap(oscClip_);
      oscClipPending_ = false;
    }
    if (clipboard::set(text)) setNotice("Copied " + std::to_string(text.size()) + " bytes from the server");
    dirty = true;
  }

#if CROSSSMUDGE_APP_CAP_SSH
  {
    std::string known;
    auto* ssh = static_cast<SshBackend*>(backend_.get());
    if (ssh->takeKnownHostsChange(known)) {
      Storage.ensureDirectoryExists(SshFiles::kDir);
      Storage.writeFile(SshFiles::kKnownHosts, String(known.c_str()));
    }
  }
#endif

  if (fontFellBack_.exchange(false)) {
    setNotice("Terminal font failed to load, using the built-in font");
    dirty = true;
  }

  const std::string status = backend_->status();
  if (status != lastStatus_) {
    const NestedRenderLock lock;
    lastStatus_ = status;
    dirty = true;
  }
  if (!notice_.empty() && !copyMode_ && millis() - noticeMs_ > 4000) {
    const NestedRenderLock lock;
    notice_.clear();
    dirty = true;
  }

  // Keys to the remote shell.
  keyinput::KeyEvent ev;
  while (keyinput::poll(ev)) {
    lastActivityMs_ = millis();
    if (copyMode_) {
      handleCopyKey(ev, dirty);
      continue;
    }
    if (isCtrlShift(ev, 'c')) {
      enterCopyMode();
      dirty = true;
      continue;
    }
    if (isCtrlShift(ev, 'v')) {
      if (state != TermBackend::State::Closed) pasteClipboard();
      dirty = true;
      continue;
    }
    if (isCtrlShiftKey(ev, '=', '+') || isCtrlShiftKey(ev, '-', '_')) {
      const int step = isCtrlShiftKey(ev, '=', '+') ? 1 : -1;
      const int size = std::clamp(static_cast<int>(prefs_.textSize) + step, 0, TerminalPrefs::kTextSizes - 1);
      if (size != static_cast<int>(prefs_.textSize)) {
        prefs_.textSize = static_cast<TerminalPrefs::TextSize>(size);
        changeDisplay();
      }
      dirty = true;
      continue;
    }
    if (isCtrlShift(ev, 'r')) {
      prefs_.orientation = static_cast<TerminalPrefs::Orientation>((static_cast<int>(prefs_.orientation) + 1) %
                                                                   TerminalPrefs::kOrientations);
      changeDisplay();
      dirty = true;
      continue;
    }
    if (state == TermBackend::State::Closed) {
      // After the session ends, Enter reconnects and Escape leaves.
      if (ev.key == keyinput::Key::Enter) {
#if CROSSSMUDGE_APP_CAP_SSH
        if (static_cast<SshBackend*>(backend_.get())->needsPassword()) {
          const NestedRenderLock lock;
          endSession();
          renderer.setOrientation(initialOrientation_);
          mode_ = Mode::Password;
          requestUpdate();
          return;
        }
#endif
        const SshProfile again = active_;
        endSession();
        startSession(again, "");
        return;
      }
      if (ev.key == keyinput::Key::Escape) {
        endSession();
        return;
      }
      continue;
    }
    bool appCursor;
    {
      std::lock_guard<std::mutex> lock(screenMutex_);
      appCursor = screen_->appCursorKeys();
      if (screen_->viewOffset() != 0) {
        screen_->resetView();
        dirty = true;
      }
    }
    backend_->send(term::encodeKey(ev, appCursor));
  }

  // Device buttons in copy mode move the copy cursor instead.
  if (copyMode_) {
    using B = MappedInputManager::Button;
    auto press = [&](keyinput::Key key) {
      keyinput::KeyEvent ev;
      ev.key = key;
      handleCopyKey(ev, dirty);
    };
    if (mappedInput.wasReleased(B::Up) || mappedInput.wasReleased(B::PageBack)) press(keyinput::Key::Up);
    if (mappedInput.wasReleased(B::Down) || mappedInput.wasReleased(B::PageForward)) press(keyinput::Key::Down);
    if (mappedInput.wasReleased(B::Left)) press(keyinput::Key::Left);
    if (mappedInput.wasReleased(B::Right)) press(keyinput::Key::Right);
    if (mappedInput.wasReleased(B::Confirm)) press(keyinput::Key::Enter);
    if (mappedInput.wasReleased(B::Back)) press(keyinput::Key::Escape);
    requestRenderWhenSettled(dirty);
    return;
  }

  // Device buttons.
  auto scroll = [&](int lines) {
    std::lock_guard<std::mutex> lock(screenMutex_);
    screen_->scrollView(lines);
    dirty = true;
  };
  if (mappedInput.wasReleased(MappedInputManager::Button::Up) ||
      mappedInput.wasReleased(MappedInputManager::Button::PageBack))
    scroll(kScrollStep);
  if (mappedInput.wasReleased(MappedInputManager::Button::Down) ||
      mappedInput.wasReleased(MappedInputManager::Button::PageForward))
    scroll(-kScrollStep);
  if (mappedInput.wasReleased(MappedInputManager::Button::Left)) {
    if (mappedInput.getHeldTime() >= kLongPressMs) {
      enterCopyMode();
    } else {
      fullRefreshNext_ = true;
    }
    dirty = true;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm) && mappedInput.getHeldTime() >= kLongPressMs &&
      state != TermBackend::State::Closed) {
    pasteClipboard();
    dirty = true;
  } else if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    if (state == TermBackend::State::Closed) {
      const SshProfile again = active_;
      endSession();
      startSession(again, "");
      return;
    }
    backend_->send("\r");
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    if (state == TermBackend::State::Closed) {
      endSession();
      return;
    }
    backend_->send("\x1b");
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Right)) {
    const unsigned long now = millis();
    if (disconnectArmedMs_ && now - disconnectArmedMs_ < kDisconnectArmMs) {
      disconnectArmedMs_ = 0;
      backend_->stop();
    } else {
      disconnectArmedMs_ = now;
      setNotice("Press Right again to disconnect");
    }
    dirty = true;
  }
  if (disconnectArmedMs_ && millis() - disconnectArmedMs_ >= kDisconnectArmMs) {
    disconnectArmedMs_ = 0;  // the "again" window closed: redraw the button label
    dirty = true;
  }

  requestRenderWhenSettled(dirty);
}

void SshTerminalActivity::requestRenderWhenSettled(const bool dirty) {
  const unsigned long now = millis();
  if (dirty) lastActivityMs_ = now;  // device buttons too
  if (dirty && !renderPending_) {
    renderPending_ = true;
    pendingSinceMs_ = now;
  }
  if (!renderPending_ && updatesSinceFull_ >= kFullRefreshEvery && now - lastActivityMs_ >= kFullRefreshIdleMs) {
    updatesSinceFull_ = 0;  // here, not only in render(), so that the next pass does not ask again
    fullRefreshNext_ = true;
    renderPending_ = true;
    pendingSinceMs_ = now;
  }
  if (!renderPending_ || now - lastRenderMs_ < kMinRenderIntervalMs) return;
  if (now - lastOutputMs_ < kOutputSettleMs && now - pendingSinceMs_ < kOutputSettleMaxMs) return;
  renderPending_ = false;
  lastRenderMs_ = now;
  requestUpdate();
}

void SshTerminalActivity::setNotice(const std::string& text) {
  const NestedRenderLock lock;
  notice_ = text;
  noticeMs_ = millis();
}

void SshTerminalActivity::enterCopyMode() {
  const NestedRenderLock renderLock;  // setNotice() below needs it, and it comes before screenMutex_
  std::lock_guard<std::mutex> lock(screenMutex_);
  if (!screen_) return;
  copyMode_ = true;
  anchorLine_ = -1;
  // Start at the shell cursor when the live screen is showing, else at the
  // top of the history page being viewed.
  if (screen_->viewOffset() == 0) {
    copyLine_ = screen_->scrollbackSize() + screen_->cursorRow();
    copyCol_ = screen_->cursorCol();
  } else {
    copyLine_ = screen_->viewTopLine();
    copyCol_ = 0;
  }
  setNotice("COPY: arrows move, Space marks, Enter copies, Esc leaves");
  fullRefreshNext_ = true;
}

void SshTerminalActivity::moveCopyCursor(int dLine, int dCol) {
  std::lock_guard<std::mutex> lock(screenMutex_);
  if (!screen_) return;
  copyLine_ = std::max(0, std::min(screen_->historyLines() - 1, copyLine_ + dLine));
  copyCol_ = std::max(0, std::min(screen_->cols() - 1, copyCol_ + dCol));
  screen_->showHistoryLine(copyLine_);
}

bool SshTerminalActivity::inSelection(int line, int col) const {
  if (!copyMode_ || anchorLine_ < 0) return false;
  int l0 = anchorLine_, c0 = anchorCol_, l1 = copyLine_, c1 = copyCol_;
  if (l1 < l0 || (l1 == l0 && c1 < c0)) {
    std::swap(l0, l1);
    std::swap(c0, c1);
  }
  if (line < l0 || line > l1) return false;
  if (line == l0 && col < c0) return false;
  if (line == l1 && col > c1) return false;
  return true;
}

void SshTerminalActivity::copySelection() {
  std::string text;
  {
    std::lock_guard<std::mutex> lock(screenMutex_);
    if (!screen_) return;
    if (anchorLine_ < 0) {
      // No mark: copy the cursor's whole line.
      text = screen_->historyText(copyLine_, 0, copyLine_, screen_->cols() - 1);
    } else {
      text = screen_->historyText(anchorLine_, anchorCol_, copyLine_, copyCol_);
    }
  }
  if (clipboard::set(text)) {
    setNotice("Copied " + std::to_string(text.size()) + " bytes");
  } else {
    setNotice("Could not save the clipboard to the SD card");
  }
}

void SshTerminalActivity::handleCopyKey(const keyinput::KeyEvent& ev, bool& dirty) {
  dirty = true;
  int page = 1;
  {
    std::lock_guard<std::mutex> lock(screenMutex_);
    if (screen_) page = std::max(1, screen_->rows() - 1);
  }
  auto leave = [&]() {
    copyMode_ = false;
    anchorLine_ = -1;
    std::lock_guard<std::mutex> lock(screenMutex_);
    if (screen_) screen_->resetView();
    fullRefreshNext_ = true;
  };
  switch (ev.key) {
    case keyinput::Key::Up:
      moveCopyCursor(-1, 0);
      break;
    case keyinput::Key::Down:
      moveCopyCursor(1, 0);
      break;
    case keyinput::Key::Left:
      moveCopyCursor(0, (ev.modifiers & keyinput::MOD_CTRL) ? -8 : -1);
      break;
    case keyinput::Key::Right:
      moveCopyCursor(0, (ev.modifiers & keyinput::MOD_CTRL) ? 8 : 1);
      break;
    case keyinput::Key::PageUp:
      moveCopyCursor(-page, 0);
      break;
    case keyinput::Key::PageDown:
      moveCopyCursor(page, 0);
      break;
    case keyinput::Key::Home:
      moveCopyCursor(0, -100000);
      break;
    case keyinput::Key::End:
      moveCopyCursor(0, 100000);
      break;
    case keyinput::Key::Escape:
      if (anchorLine_ >= 0) {
        anchorLine_ = -1;
        setNotice("COPY: mark cleared");
      } else {
        leave();
        setNotice("");
      }
      break;
    case keyinput::Key::Enter:
      // Device Confirm and keyboard Enter: mark first, copy on the second press.
      // A keyboard user can also copy a line straight away with 'y'.
      if (anchorLine_ < 0) {
        anchorLine_ = copyLine_;
        anchorCol_ = copyCol_;
        setNotice("COPY: move to the end, then Enter");
      } else {
        copySelection();
        leave();
      }
      break;
    case keyinput::Key::Char:
      if (ev.codepoint == ' ' || ev.codepoint == 'v') {
        anchorLine_ = copyLine_;
        anchorCol_ = copyCol_;
        setNotice("COPY: move to the end, then Enter");
      } else if (ev.codepoint == 'y') {
        copySelection();
        leave();
      } else if (ev.codepoint == 'q' || isCtrlShift(ev, 'c')) {
        leave();
        setNotice("");
      } else if (ev.codepoint == 'k') {
        moveCopyCursor(-1, 0);
      } else if (ev.codepoint == 'j') {
        moveCopyCursor(1, 0);
      } else if (ev.codepoint == 'h') {
        moveCopyCursor(0, -1);
      } else if (ev.codepoint == 'l') {
        moveCopyCursor(0, 1);
      }
      break;
    default:
      break;
  }
}

void SshTerminalActivity::pasteClipboard() {
  if (!backend_) return;
  const std::string text = clipboard::get();
  if (text.empty()) {
    setNotice("Clipboard is empty");
    return;
  }
  bool bracketed;
  {
    std::lock_guard<std::mutex> lock(screenMutex_);
    bracketed = screen_ && screen_->bracketedPaste();
    if (screen_) screen_->resetView();
  }
  backend_->send(term::encodePaste(text, bracketed));
}

void SshTerminalActivity::render(RenderLock&&) {
  switch (mode_) {
    case Mode::List:
      renderList();
      break;
    case Mode::ShowKey:
      renderShowKey();
      break;
    case Mode::Password:
      renderPassword();
      break;
    case Mode::Passphrase:
      renderPassphrase();
      break;
    case Mode::Terminal:
      renderTerminal();
      break;
  }
}

void SshTerminalActivity::renderList() {
  const auto& m = UITheme::getInstance().getMetrics();
  const int w = renderer.getScreenWidth();
  renderer.clearScreen();
  GUI.drawHeader(renderer, Rect{0, m.topPadding, w, m.headerHeight}, "SSH Terminal",
                 isSshAvailable() ? "Saved hosts" : "Simulator: local echo");

  const int lh = renderer.getLineHeight(UI_12_FONT_ID) + 16;
  int y = m.topPadding + m.headerHeight + 20;
  const int count = static_cast<int>(profiles_.size());
  for (int i = 0; i < count + kExtraRows; i++) {
    std::string label;
    if (i < count) {
      const auto& p = profiles_[static_cast<size_t>(i)];
      label = p.name + "  (" + (p.user.empty() ? "" : p.user + "@") + p.host +
              (p.port != 22 ? ":" + std::to_string(p.port) : "") + ")";
    } else if (i == count) {
      label = "Show device key";
    } else if (i == count + 1) {
      label = std::string("Screen: ") + TerminalPrefs::label(prefs_.orientation);
    } else if (i == count + 2) {
      label = std::string("Text size: ") + TerminalPrefs::label(prefs_.textSize);
    } else {
      label = std::string("Button hints: ") + (prefs_.buttonHints ? "On" : "Off");
    }
    label = renderer.truncatedText(UI_12_FONT_ID, label.c_str(), w - 48);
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
  if (!listError_.empty()) note(listError_);
  if (count == 0) {
    note("No saved hosts. Add /.crosssmudge/ssh/hosts.json on the SD card, for example:");
    note("[{\"name\": \"Home\", \"host\": \"192.168.1.10\", \"port\": 22, \"user\": \"me\"}]");
  }
  if (!lastStatus_.empty()) note(lastStatus_);

  const auto labels = mappedInput.mapLabels(tr(STR_BACK), tr(STR_SELECT), "Up", "Down");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  renderer.displayBuffer();
}

void SshTerminalActivity::renderShowKey() {
  const auto& m = UITheme::getInstance().getMetrics();
  const int w = renderer.getScreenWidth();
  renderer.clearScreen();
  GUI.drawHeader(renderer, Rect{0, m.topPadding, w, m.headerHeight}, "Device key", "Add it to authorized_keys");
  int y = m.topPadding + m.headerHeight + 20;
  const int lh = renderer.getLineHeight(SMALL_FONT_ID) + 2;
  for (const auto& line : renderer.wrappedText(SMALL_FONT_ID, publicKey_.c_str(), w - 48, 12)) {
    renderer.drawText(SMALL_FONT_ID, 24, y, line.c_str(), true);
    y += lh;
  }
  y += 16;
  const bool plain = SshKeyStore::state() == SshKeyStore::State::Plain;
  const char* note =
      plain ? "The same line is in /.crosssmudge/ssh/id_ed25519.pub on the SD card. The private key has NO "
              "passphrase yet: press Confirm to add one."
            : "The same line is in /.crosssmudge/ssh/id_ed25519.pub on the SD card. The private key stays in "
              "internal flash, encrypted with your passphrase. Use it with a limited account on the server.";
  for (const auto& line : renderer.wrappedText(SMALL_FONT_ID, note, w - 48, 6)) {
    renderer.drawText(SMALL_FONT_ID, 24, y, line.c_str(), true);
    y += lh;
  }
  const auto labels = mappedInput.mapLabels(tr(STR_BACK), plain ? "Protect" : "Change", "", "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  renderer.displayBuffer();
}

void SshTerminalActivity::renderPassphrase() {
  const auto& m = UITheme::getInstance().getMetrics();
  const int w = renderer.getScreenWidth();
  renderer.clearScreen();
  const char* subtitle = passPurpose_ == PassPurpose::Unlock    ? "Unlock"
                         : passPurpose_ == PassPurpose::Change  ? "Change passphrase"
                         : passPurpose_ == PassPurpose::Protect ? "Add a passphrase"
                                                                : "New key";
  GUI.drawHeader(renderer, Rect{0, m.topPadding, w, m.headerHeight}, "Device key", subtitle);
  int y = m.topPadding + m.headerHeight + 30;
  const char* prompt = passStep_ == PassStep::Unlock ? "Type the device key passphrase, then Enter."
                       : passStep_ == PassStep::Old  ? "Type the current passphrase, then Enter."
                       : passStep_ == PassStep::New  ? "Choose a passphrase (6 characters or more), then Enter."
                                                     : "Type the new passphrase again, then Enter.";
  const int lh = renderer.getLineHeight(UI_12_FONT_ID);
  for (const auto& line : renderer.wrappedText(UI_12_FONT_ID, prompt, w - 48, 3)) {
    renderer.drawText(UI_12_FONT_ID, 24, y, line.c_str(), true);
    y += lh + 4;
  }
  y += 16;
  const std::string masked = passBusySince_ ? "Working..." : std::string(passInput_.size(), '*') + "_";
  renderer.drawRect(20, y - 8, w - 40, lh + 16, true);
  renderer.drawText(UI_12_FONT_ID, 30, y, masked.c_str(), true);
  y += lh + 30;
  auto note = [&](const std::string& text, bool bold) {
    for (const auto& line : renderer.wrappedText(SMALL_FONT_ID, text.c_str(), w - 48, 6)) {
      renderer.drawText(SMALL_FONT_ID, 24, y, line.c_str(), true, bold ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR);
      y += renderer.getLineHeight(SMALL_FONT_ID) + 2;
    }
    y += 8;
  };
  if (!passMessage_.empty()) note(passMessage_, true);
  if (passStep_ == PassStep::New) {
    note(
        "The passphrase encrypts the SSH key stored on this device. It can't be recovered: if you forget it, "
        "you'll need a new key and to add it to your servers again.",
        false);
  }
  note("Type with a keyboard. Esc or Back cancels.", false);
  const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  renderer.displayBuffer();
}

void SshTerminalActivity::renderPassword() {
  const auto& m = UITheme::getInstance().getMetrics();
  const int w = renderer.getScreenWidth();
  renderer.clearScreen();
  GUI.drawHeader(renderer, Rect{0, m.topPadding, w, m.headerHeight}, "Password",
                 (active_.user + "@" + active_.host).c_str());
  int y = m.topPadding + m.headerHeight + 30;
  renderer.drawText(UI_12_FONT_ID, 24, y, "Type the password, then Enter. Esc cancels.", true);
  y += renderer.getLineHeight(UI_12_FONT_ID) + 20;
  const std::string masked(passwordInput_.size(), '*');
  renderer.drawRect(20, y - 8, w - 40, renderer.getLineHeight(UI_12_FONT_ID) + 16, true);
  renderer.drawText(UI_12_FONT_ID, 30, y, (masked + "_").c_str(), true);
  const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  renderer.displayBuffer();
}

bool SshTerminalActivity::prepareTerminalFont() {
  // An SD font only has the glyphs and widths it has read from the card, and
  // looks up any other one in the file each time it is used. So read what this
  // screen needs first. Both stay in memory, so most frames read nothing.
  auto& regular = frameGlyphs_[0];
  auto& bold = frameGlyphs_[1];
  regular.clear();
  bold.clear();
  for (uint32_t c = ' '; c <= '~'; c++) regular.push_back(c);                       // also covers the status bar
  if (backend_ && backend_->state() == TermBackend::State::Closed) bold = regular;  // the disconnected banner
  {
    std::lock_guard<std::mutex> lock(screenMutex_);
    for (int row = 0; screen_ && row < screen_->rows(); row++) {
      for (int col = 0; col < screen_->cols(); col++) {
        const term::Cell& c = screen_->viewCell(col, row);
        const uint32_t ch = term::lookOf(c, false).ch;
        auto& set = (c.attr & term::ATTR_BOLD) ? bold : regular;
        const auto at = std::lower_bound(set.begin(), set.end(), ch);
        if (ch == 0 || (at != set.end() && *at == ch) || set.size() >= SdCardFont::MAX_PAGE_GLYPHS) continue;
        set.insert(at, ch);
      }
    }
  }
  for (int i = 0; i < 2; i++) {
    const auto& set = frameGlyphs_[i];
    if (set.empty()) continue;
    const uint8_t styleMask = 1 << (i == 0 ? EpdFontFamily::REGULAR : EpdFontFamily::BOLD);
    termFont_->prewarmCodepoints(set.data(), set.size(), styleMask, /*metadataOnly=*/false, /*includeKerning=*/false);
    if (termFont_->lastPrewarmFailed()) return false;
    renderer.ensureSdCardFontReady(fontId_, set.data(), set.size(), false, false, styleMask);
  }
  return true;
}

void SshTerminalActivity::renderTerminal() {
  bool drawn = false;
  bool fallback = false;
  if (termFont_ && fontId_ == termFontId_) {
    fallback = !prepareTerminalFont();
    if (!fallback) {
      const uint32_t failedBefore = termFont_->glyphLoadFailures();
      drawTerminalContents();
      // Glyphs past the cap load on demand; if any of those failed, the font is
      // not usable on this screen.
      fallback = termFont_->glyphLoadFailures() != failedBefore;
      drawn = !fallback;
    }
  }
  if (fallback) {
    LOG_ERR("SSH", "Terminal font glyphs failed to load, using the built-in font");
    unloadTerminalFont();  // keeps the grid; glyphs are centred in the cells
    fontFellBack_ = true;  // loop() shows the notice; notice_ belongs to it
  }
  if (!drawn) drawTerminalContents();

  const bool full = fullRefreshNext_.exchange(false) || updatesSinceFull_ >= kFullRefreshForced;
  if (full) updatesSinceFull_ = 0;
  const auto mode = full ? HalDisplay::RefreshMode::FULL_REFRESH : HalDisplay::RefreshMode::FAST_REFRESH;
  if (renderer.displayIfChanged(shown_, mode) && !full) ++updatesSinceFull_;
}

void SshTerminalActivity::drawTerminalContents() {
  renderer.clearScreen();
  const int w = renderer.getScreenWidth();

  // Status bar: host or what is happening.
  std::string status = lastStatus_;
  if (!notice_.empty()) status = notice_;
  if (capsShown_) status = "CAPS  " + status;
  {
    std::lock_guard<std::mutex> lock(screenMutex_);
    if (screen_ && screen_->viewOffset() > 0) {
      status += "   [history -" + std::to_string(screen_->viewOffset()) + "]";
    }
  }
  const int gridW = screen_ ? screen_->cols() * cellW_ : w - 2 * originX_;
  status = renderer.truncatedText(fontId_, status.c_str(), gridW);
  renderer.drawText(fontId_, originX_, statusY_, status.c_str(), true);
  renderer.drawLine(originX_, originY_ - 2, originX_ + gridW - 1, originY_ - 2, true);

  {
    std::lock_guard<std::mutex> lock(screenMutex_);
    if (screen_) {
      const bool live = screen_->viewOffset() == 0;
      const bool showCursor =
          live && !copyMode_ && screen_->cursorVisible() && backend_ && backend_->state() == TermBackend::State::Open;
      const int topLine = screen_->viewTopLine();
      char utf8[5];
      for (int row = 0; row < screen_->rows(); row++) {
        const int y = originY_ + row * cellH_;
        for (int col = 0; col < screen_->cols(); col++) {
          const term::Cell& c = screen_->viewCell(col, row);
          const bool cursorHere = showCursor && row == screen_->cursorRow() && col == screen_->cursorCol();
          const bool selected = inSelection(topLine + row, col);
          const term::CellLook look = term::lookOf(c, cursorHere || selected);
          const int x = originX_ + col * cellW_;
          if (look.filled) renderer.fillRect(x, y, cellW_, cellH_, true);
          if (copyMode_ && topLine + row == copyLine_ && col == copyCol_) {
            renderer.drawRect(x, y, cellW_, cellH_, !look.filled);
            renderer.drawRect(x + 1, y + 1, cellW_ - 2, cellH_ - 2, !look.filled);
          }
          if (look.ch != ' ' && look.ch != 0) {
            keyinput::encodeUtf8(look.ch, utf8);
            const auto style = (c.attr & term::ATTR_BOLD) ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR;
            const int gw = renderer.getTextWidth(fontId_, utf8, style);
            renderer.drawText(fontId_, x + (cellW_ - gw) / 2, y, utf8, look.glyphBlack, style);
          }
          if (c.attr & term::ATTR_UNDERLINE)
            renderer.drawLine(x, y + cellH_ - 2, x + cellW_ - 1, y + cellH_ - 2, !look.filled);
        }
      }
      screen_->clearDirty();
    }
  }

  if (backend_ && backend_->state() == TermBackend::State::Closed) drawDisconnectedBanner();
  if (prefs_.buttonHints) drawButtonLabels();
}

void SshTerminalActivity::drawButtonLabels() {
  // Short labels: a hint is about ten characters wide. The long presses
  // (Confirm: paste, Left: copy mode) are in the docs and the copy mode notice.
  const bool closed = backend_ && backend_->state() == TermBackend::State::Closed;
  MappedInputManager::Labels labels;
  if (copyMode_) {
    labels = mappedInput.mapLabels("Leave", anchorLine_ < 0 ? "Mark" : "Copy", "Left", "Right");
  } else if (closed) {
    labels = mappedInput.mapLabels("Leave", "Connect", "Refresh", "");
  } else {
    labels = mappedInput.mapLabels("Esc", "Enter", "Refresh", disconnectArmedMs_ ? "Quit?" : "Quit");
  }
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

void SshTerminalActivity::drawDisconnectedBanner() {
  // An inverse box over the bottom of the screen, so an ended session is
  // obvious even when the last output filled the screen.
  // Spans the grid only, so it stays clear of the button hints.
  const int h = renderer.getScreenHeight();
  const int gridW = screen_ ? screen_->cols() * cellW_ : renderer.getScreenWidth() - 2 * originX_;
  const int lineH = cellH_ + 2;
  const int boxH = lineH * 2 + kStatusBarPad * 4;
  const int y = h - boxH - kStatusBarPad - bottomInset_;
  renderer.fillRect(originX_, y, gridW, boxH, true);
  const int textX = originX_ + 12;
  const int textW = gridW - 24;
  std::string reason = lastStatus_.empty() ? "Disconnected" : lastStatus_;
  reason = renderer.truncatedText(fontId_, reason.c_str(), textW);
  renderer.drawText(fontId_, textX, y + kStatusBarPad * 2, reason.c_str(), false, EpdFontFamily::BOLD);
  const std::string hint = renderer.truncatedText(fontId_, "Confirm: reconnect    Back: leave", textW);
  renderer.drawText(fontId_, textX, y + kStatusBarPad * 2 + lineH, hint.c_str(), false);
}
