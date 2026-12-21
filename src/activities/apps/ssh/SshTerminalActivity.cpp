#include "SshTerminalActivity.h"

#include <FontCacheManager.h>
#include <HalStorage.h>
#include <I18n.h>
#include <KeyEncoder.h>
#include <KeyInput.h>
#include <Logging.h>
#include <SdCardFont.h>

#include <algorithm>

#include "activities/network/WifiSelectionActivity.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "network/WifiUtils.h"

#if CROSSSMUDGE_APP_CAP_SSH
#include "SshBackend.h"
#include "SshKeyStore.h"
#endif

namespace {

constexpr unsigned long kMinRenderIntervalMs = 120;  // batch bursts of output into one e-ink update
constexpr int kFullRefreshEvery = 40;                // fast updates between ghost-clearing full refreshes
constexpr unsigned long kDisconnectArmMs = 3000;
constexpr int kScrollStep = 5;
constexpr int kStatusBarPad = 4;

// Monospace terminal font. scripts/build-terminal-font.sh makes it (JetBrains
// Mono Nerd Font Mono by default, sized for 80 columns in landscape); any other
// Nerd Font converted the same way can replace it without a rebuild. It sits
// outside /.fonts so it is not offered as a reader font.
constexpr const char* kTerminalFontPaths[] = {"/.crosssmudge/fonts/terminal.cpfont"};
constexpr int kTerminalFontId = 0x7E57F047;  // fixed id, distinct from the generated built-in ids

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
  keyinput::setCaptureEnabled(true);
  reloadProfiles();
  requestUpdate();
}

void SshTerminalActivity::onExit() {
  endSession();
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
  selected_ = std::clamp(selected_, 0, static_cast<int>(profiles_.size()));  // last row is "Device key"
}

void SshTerminalActivity::connect(const SshProfile& profile, const std::string& password) {
  active_ = profile;
#if !defined(SIMULATOR)
  if (!hasActiveStationWifiConnection()) {
    usedWifi_ = true;
    const std::string pw = password;
    startActivityForResult(std::make_unique<WifiSelectionActivity>(renderer, mappedInput),
                           [this, pw](const ActivityResult&) {
                             if (hasActiveStationWifiConnection()) {
                               startSession(active_, pw);
                             } else {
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
  renderer.setOrientation(GfxRenderer::Orientation::LandscapeCounterClockwise);
  layoutTerminal();

#if CROSSSMUDGE_APP_CAP_SSH
  std::string error;
  if (!SshKeyStore::ensureKey(&error)) {
    LOG_ERR("SSH", "Device key: %s", error.c_str());
  }
  const std::string known =
      Storage.exists(SshFiles::kKnownHosts) ? std::string(Storage.readFile(SshFiles::kKnownHosts).c_str()) : "";
  backend_ = std::make_unique<SshBackend>(profile, password, known, screen_->cols(), screen_->rows());
#else
  (void)profile;
  (void)password;
  backend_ = std::make_unique<EchoBackend>();
#endif
  {
    std::lock_guard<std::mutex> lock(screenMutex_);
    screen_->setReply([this](const std::string& reply) {
      if (backend_) backend_->send(reply);
    });
  }
  mode_ = Mode::Terminal;
  fullRefreshNext_ = true;
  backend_->start();
  requestUpdate();
}

void SshTerminalActivity::endSession() {
  if (backend_) {
    backend_->stop();
    backend_.reset();
  }
}

bool SshTerminalActivity::loadTerminalFont() {
  if (termFont_) return true;
  if (renderer.getFontMap().count(kTerminalFontId) != 0) return false;
  for (const char* path : kTerminalFontPaths) {
    if (!Storage.exists(path)) continue;
    auto* font = new (std::nothrow) SdCardFont();
    if (!font) return false;
    if (!font->load(path)) {
      LOG_ERR("SSH", "Terminal font %s failed to load", path);
      delete font;
      continue;
    }
    renderer.registerSdCardFont(kTerminalFontId, font);
    renderer.insertFont(kTerminalFontId, EpdFontFamily(font->getEpdFont(0), font->getEpdFont(1), font->getEpdFont(2),
                                                       font->getEpdFont(3)));
    termFont_ = font;
    termFontId_ = kTerminalFontId;
    LOG_INF("SSH", "Terminal font %s", path);
    return true;
  }
  return false;
}

void SshTerminalActivity::unloadTerminalFont() {
  if (!termFont_) return;
  if (fontId_ == termFontId_) fontId_ = SMALL_FONT_ID;
  renderer.removeFont(termFontId_);  // also drops it from the SD font map
  delete termFont_;
  termFont_ = nullptr;
  termFontId_ = 0;
}

void SshTerminalActivity::layoutTerminal() {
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
  originY_ = cellH_ + kStatusBarPad * 2;
  const int cols = std::max(20, renderer.getScreenWidth() / cellW_);
  const int rows = std::max(5, (renderer.getScreenHeight() - originY_) / cellH_);
  std::lock_guard<std::mutex> lock(screenMutex_);
  if (!screen_) {
    screen_ = std::make_unique<term::TermScreen>(cols, rows, 300);
  } else {
    screen_->reset();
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
    case Mode::Terminal:
      loopTerminal();
      break;
  }
}

void SshTerminalActivity::loopList() {
  const int count = static_cast<int>(profiles_.size()) + 1;  // + "Device key"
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

  if (selected_ == static_cast<int>(profiles_.size())) {
#if CROSSSMUDGE_APP_CAP_SSH
    std::string error;
    publicKey_ = SshKeyStore::ensureKey(&error) ? SshKeyStore::publicKeyLine() : "Key error: " + error;
#else
    publicKey_ = "SSH is not built into this firmware (simulator).";
#endif
    mode_ = Mode::ShowKey;
    requestUpdate();
    return;
  }
  lastStatus_.clear();
  connect(profiles_[static_cast<size_t>(selected_)], "");
}

void SshTerminalActivity::loopShowKey() {
  keyinput::KeyEvent ev;
  bool back = false;
  while (keyinput::poll(ev)) {
    if (ev.key == keyinput::Key::Escape || ev.key == keyinput::Key::Enter) back = true;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Back) ||
      mappedInput.wasReleased(MappedInputManager::Button::Confirm))
    back = true;
  if (back) {
    mode_ = Mode::List;
    requestUpdate();
  }
}

void SshTerminalActivity::loopPassword() {
  keyinput::KeyEvent ev;
  bool changed = false;
  while (keyinput::poll(ev)) {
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
    passwordInput_.clear();
    mode_ = Mode::List;
    changed = true;
  }
  if (changed) requestUpdate();
}

void SshTerminalActivity::loopTerminal() {
  if (!backend_) {
    mode_ = Mode::List;
    renderer.setOrientation(initialOrientation_);
    requestUpdate();
    return;
  }

  bool dirty = false;
  const auto state = backend_->state();

  // Remote output into the screen model.
  std::string output;
  backend_->takeOutput(output);
  if (!output.empty()) {
    std::lock_guard<std::mutex> lock(screenMutex_);
    screen_->resetView();
    screen_->write(output);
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

  const std::string status = backend_->status();
  if (status != lastStatus_) {
    lastStatus_ = status;
    dirty = true;
  }

  // Keys to the remote shell.
  keyinput::KeyEvent ev;
  while (keyinput::poll(ev)) {
    if (state == TermBackend::State::Closed) {
      // After the session ends, Enter reconnects and Escape leaves.
      if (ev.key == keyinput::Key::Enter) {
#if CROSSSMUDGE_APP_CAP_SSH
        if (static_cast<SshBackend*>(backend_.get())->needsPassword()) {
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
    fullRefreshNext_ = true;
    dirty = true;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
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
      lastStatus_ = "Press Right again to disconnect";
    }
    dirty = true;
  }

  if (dirty) renderPending_ = true;
  if (renderPending_ && millis() - lastRenderMs_ >= kMinRenderIntervalMs) {
    renderPending_ = false;
    lastRenderMs_ = millis();
    requestUpdate();
  }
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
  for (int i = 0; i <= count; i++) {
    std::string label;
    if (i < count) {
      const auto& p = profiles_[static_cast<size_t>(i)];
      label = p.name + "  (" + (p.user.empty() ? "" : p.user + "@") + p.host +
              (p.port != 22 ? ":" + std::to_string(p.port) : "") + ")";
    } else {
      label = "Show device key";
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
  for (const auto& line :
       renderer.wrappedText(SMALL_FONT_ID,
                            "The same line is in /.crosssmudge/ssh/id_ed25519.pub on the SD card. Use a "
                            "dedicated account with limited rights: the private key is stored unencrypted.",
                            w - 48, 6)) {
    renderer.drawText(SMALL_FONT_ID, 24, y, line.c_str(), true);
    y += lh;
  }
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

void SshTerminalActivity::renderTerminal() {
  // An SD font only has the glyphs it has read from the card, so the screen is
  // drawn twice: a scan pass that collects the codepoints, then the real one.
  auto* fcm = renderer.isSdCardFont(fontId_) ? renderer.getFontCacheManager() : nullptr;
  if (fcm) {
    bool ready;
    {
      auto scope = fcm->createPrewarmScope();
      drawTerminalContents();
      ready = scope.endScanAndPrewarm();
    }
    if (!ready) {
      LOG_ERR("SSH", "Terminal font prewarm failed, using the built-in font");
      unloadTerminalFont();  // keeps the grid; glyphs are centred in the cells
    }
  }
  drawTerminalContents();

  const bool full = fullRefreshNext_ || ++updatesSinceFull_ >= kFullRefreshEvery;
  if (full) {
    fullRefreshNext_ = false;
    updatesSinceFull_ = 0;
  }
  renderer.displayBuffer(full ? HalDisplay::RefreshMode::FULL_REFRESH : HalDisplay::RefreshMode::FAST_REFRESH);
}

void SshTerminalActivity::drawTerminalContents() {
  renderer.clearScreen();
  const int w = renderer.getScreenWidth();

  // Status bar: host or what is happening.
  std::string status = lastStatus_;
  {
    std::lock_guard<std::mutex> lock(screenMutex_);
    if (screen_ && screen_->viewOffset() > 0) {
      status += "   [history -" + std::to_string(screen_->viewOffset()) + "]";
    }
  }
  status = renderer.truncatedText(fontId_, status.c_str(), w - 8);
  renderer.drawText(fontId_, 4, kStatusBarPad, status.c_str(), true);
  renderer.drawLine(0, originY_ - 2, w - 1, originY_ - 2, true);

  {
    std::lock_guard<std::mutex> lock(screenMutex_);
    if (screen_) {
      const bool live = screen_->viewOffset() == 0;
      const bool showCursor =
          live && screen_->cursorVisible() && backend_ && backend_->state() == TermBackend::State::Open;
      char utf8[5];
      for (int row = 0; row < screen_->rows(); row++) {
        const int y = originY_ + row * cellH_;
        for (int col = 0; col < screen_->cols(); col++) {
          const term::Cell& c = screen_->viewCell(col, row);
          const bool cursorHere = showCursor && row == screen_->cursorRow() && col == screen_->cursorCol();
          const bool inverse = ((c.attr & term::ATTR_INVERSE) != 0) != cursorHere;
          const int x = col * cellW_;
          if (inverse) renderer.fillRect(x, y, cellW_, cellH_, true);
          if (c.ch != ' ' && c.ch != 0) {
            keyinput::encodeUtf8(c.ch, utf8);
            const auto style = (c.attr & term::ATTR_BOLD) ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR;
            const int gw = renderer.getTextWidth(fontId_, utf8, style);
            renderer.drawText(fontId_, x + (cellW_ - gw) / 2, y, utf8, !inverse, style);
          }
          if (c.attr & term::ATTR_UNDERLINE)
            renderer.drawLine(x, y + cellH_ - 2, x + cellW_ - 1, y + cellH_ - 2, !inverse);
        }
      }
      screen_->clearDirty();
    }
  }
}
