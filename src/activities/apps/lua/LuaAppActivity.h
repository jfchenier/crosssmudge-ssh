#pragma once

#include <memory>
#include <mutex>
#include <string>

#include "GfxRenderer.h"
#include "KeyInput.h"
#include "MappedInputManager.h"
#include "activities/Activity.h"
#include "activities/apps/lua/AppPermissions.h"
#include "activities/apps/lua/LuaRunner.h"
#include "activities/network/WifiSelectionActivity.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "network/AppHttpClient.h"
#include "network/WifiUtils.h"

class LuaAppActivity : public Activity {
 public:
  LuaAppActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const std::string& appDir,
                 const std::string& appName, const std::string& entryScript = "main.lua")
      : Activity(appName.c_str(), renderer, mappedInput),
        appDir_(appDir),
        appName_(appName),
        entryScript_(entryScript) {
    // Generate a simple appId from folder name
    size_t lastSlash = appDir_.find_last_of("/\\");
    if (lastSlash != std::string::npos && lastSlash + 1 < appDir_.length()) {
      appId_ = appDir_.substr(lastSlash + 1);
    } else {
      appId_ = appName_;
    }
  }

  void onEnter() override {
    Activity::onEnter();
    initialOrientation_ = renderer.getOrientation();
    runner_ = std::make_unique<ink::LuaRunner>(renderer, mappedInput, appDir_, appId_);

    if (!runner_->init()) {
      const std::string& err = runner_->getErrorMessage();
      renderError(err.empty() ? "Failed to initialize Lua VM" : err.c_str());
      return;
    }

    // Device permissions are asked for before any of the app's code runs.
    pendingPermissions_ = app_permissions::missing(appId_, runner_->permissions());
    if (!pendingPermissions_.empty()) {
      requestUpdate();
      return;
    }
    startApp();
  }

  void startApp() {
    // Keeps the render task away until the script is loaded.
    const NestedRenderLock renderLock;
    std::string scriptPath = appDir_ + "/" + entryScript_;
    if (!runner_->loadScript(scriptPath)) {
      renderError(runner_->getErrorMessage().c_str());
      return;
    }

    // Apps that declare the "keyboard" permission receive typed keys. Only
    // then does USB serial stop acting as the file-transfer channel.
    if (runner_->hasPermission("keyboard")) {
      keyinput::setCaptureEnabled(true);
    }

    {
      std::lock_guard<std::mutex> lock(luaMutex_);
      runner_->onInit();
    }
    requestUpdate();
  }

  bool preventAutoSleep() override { return runner_ && runner_->preventAutoSleep(); }

  void loop() override {
    if (!runner_ || runner_->shouldExit()) {
      finish();
      return;
    }

    if (!pendingPermissions_.empty()) {
      if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
        const NestedRenderLock renderLock;  // the prompt may still be drawing the list
        app_permissions::allow(appId_, pendingPermissions_);
        pendingPermissions_.clear();
        startApp();
      } else if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
        finish();
      }
      return;
    }

    if (runner_->hasError()) {
      if (mappedInput.wasReleased(MappedInputManager::Button::Back) ||
          mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
        finish();
        return;
      }
      return;
    }

    bool buttonHandled = false;

    if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      std::lock_guard<std::mutex> lock(luaMutex_);
      runner_->onButton("back", true);
      buttonHandled = true;
    }
    if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
      std::lock_guard<std::mutex> lock(luaMutex_);
      runner_->onButton("confirm", true);
      buttonHandled = true;
    }
    if (mappedInput.wasReleased(MappedInputManager::Button::Left)) {
      std::lock_guard<std::mutex> lock(luaMutex_);
      runner_->onButton("left", true);
      buttonHandled = true;
    }
    if (mappedInput.wasReleased(MappedInputManager::Button::Right)) {
      std::lock_guard<std::mutex> lock(luaMutex_);
      runner_->onButton("right", true);
      buttonHandled = true;
    }
    if (mappedInput.wasReleased(MappedInputManager::Button::Up)) {
      std::lock_guard<std::mutex> lock(luaMutex_);
      runner_->onButton("up", true);
      buttonHandled = true;
    } else if (mappedInput.wasReleased(MappedInputManager::Button::PageBack)) {
      std::lock_guard<std::mutex> lock(luaMutex_);
      runner_->onButton("page_back", true);
      buttonHandled = true;
    }
    if (mappedInput.wasReleased(MappedInputManager::Button::Down)) {
      std::lock_guard<std::mutex> lock(luaMutex_);
      runner_->onButton("down", true);
      buttonHandled = true;
    } else if (mappedInput.wasReleased(MappedInputManager::Button::PageForward)) {
      std::lock_guard<std::mutex> lock(luaMutex_);
      runner_->onButton("page_forward", true);
      buttonHandled = true;
    }

    {
      uint32_t requestId = 0;
      AppHttp::Response response;
      if (AppHttp::takeResult(requestId, response)) {
        std::lock_guard<std::mutex> lock(luaMutex_);
        runner_->onHttpResult(requestId, response.ok, response.status, response.body, response.truncated,
                              response.error);
        buttonHandled = true;
      }
    }

    {
      std::lock_guard<std::mutex> lock(luaMutex_);
      if (runner_->onNetPoll()) buttonHandled = true;
    }

    if (runner_->checkAndClearWifiConnectRequested()) {
      usedWifi_ = true;
      startActivityForResult(std::make_unique<WifiSelectionActivity>(renderer, mappedInput),
                             [this](const ActivityResult&) {
                               if (!runner_) return;
                               {
                                 std::lock_guard<std::mutex> lock(luaMutex_);
                                 runner_->onWifi(hasActiveStationWifiConnection());
                               }
                               requestUpdate();
                             });
      return;
    }

    if (auto request = runner_->takeTextRequest()) {
      startActivityForResult(std::make_unique<KeyboardEntryActivity>(
                                 renderer, mappedInput, request->title, request->text, request->maxBytes,
                                 request->secret ? InputType::Password : InputType::Text),
                             [this](const ActivityResult& result) {
                               if (!runner_) return;
                               const auto* entered =
                                   result.isCancelled ? nullptr : std::get_if<KeyboardResult>(&result.data);
                               {
                                 std::lock_guard<std::mutex> lock(luaMutex_);
                                 runner_->onTextInput(entered ? &entered->text : nullptr);
                               }
                               requestUpdate();
                             });
      return;
    }

    if (keyinput::captureEnabled()) {
      // Bounded so a flood of pasted text cannot starve rendering.
      keyinput::KeyEvent ev;
      for (int i = 0; i < kMaxKeysPerLoop && keyinput::poll(ev); i++) {
        std::lock_guard<std::mutex> lock(luaMutex_);
        runner_->onKey(ev);
        buttonHandled = true;
        if (runner_->hasError() || runner_->shouldExit()) break;
      }
    }

    int tx = 0, ty = 0;
    if (mappedInput.wasScreenTapped(tx, ty)) {
      std::lock_guard<std::mutex> lock(luaMutex_);
      runner_->onTap(tx, ty);
      runner_->onTouch(tx, ty, "tap");
      buttonHandled = true;
    }

    auto swipe = mappedInput.wasSwipe();
    if (swipe != MappedInputManager::SwipeDir::None) {
      const char* dirStr = "none";
      if (swipe == MappedInputManager::SwipeDir::Up)
        dirStr = "up";
      else if (swipe == MappedInputManager::SwipeDir::Down)
        dirStr = "down";
      else if (swipe == MappedInputManager::SwipeDir::Left)
        dirStr = "left";
      else if (swipe == MappedInputManager::SwipeDir::Right)
        dirStr = "right";
      std::lock_guard<std::mutex> lock(luaMutex_);
      runner_->onSwipe(dirStr);
      buttonHandled = true;
    }

    {
      std::lock_guard<std::mutex> lock(luaMutex_);
      runner_->onUpdate();
    }

    if ((buttonHandled && !runner_->isInkApp()) || runner_->hasError() ||
        (runner_ && runner_->checkAndClearRedrawRequested())) {
      if (runner_->shouldExit()) {
        finish();
        return;
      }
      requestUpdate();
    }
  }

  void render(RenderLock&& lock) override {
    if (!runner_) return;
    if (!pendingPermissions_.empty()) {
      renderPermissionPrompt();
      return;
    }
    if (runner_->hasError()) {
      renderError(runner_->getErrorMessage().c_str());
      return;
    }
    {
      std::lock_guard<std::mutex> lk(luaMutex_);
      runner_->onDraw();
    }
    if (runner_->hasError()) {
      renderError(runner_->getErrorMessage().c_str());
      return;
    }
    HalDisplay::RefreshMode refreshMode = (runner_ && runner_->checkAndClearFullRefreshRequested())
                                              ? HalDisplay::RefreshMode::FULL_REFRESH
                                              : HalDisplay::RefreshMode::FAST_REFRESH;
    renderer.displayBuffer(refreshMode);
  }

  void onExit() override {
    keyinput::setCaptureEnabled(false);
#if !defined(SIMULATOR)
    // Wi-Fi is brought up for the app and released when it exits, as the
    // App Store does, to protect battery life.
    if (usedWifi_ && WiFi.getMode() != WIFI_MODE_NULL) {
      WiFi.disconnect(false);
      delay(30);
      WiFi.mode(WIFI_OFF);
    }
#endif
    {
      std::lock_guard<std::mutex> lock(luaMutex_);
      if (runner_) {
        runner_->onExit();
        runner_->shutdown();
        runner_.reset();
      }
    }
    renderer.setOrientation(initialOrientation_);
    Activity::onExit();
  }

 private:
  static constexpr int kMaxKeysPerLoop = 32;
  bool usedWifi_ = false;

  std::string appDir_;
  std::string appName_;
  std::string entryScript_;
  std::string appId_;
  std::unique_ptr<ink::LuaRunner> runner_;
  std::mutex luaMutex_;
  GfxRenderer::Orientation initialOrientation_ = GfxRenderer::Orientation::Portrait;
  std::vector<std::string> pendingPermissions_;  // asked for, not allowed yet

  void renderPermissionPrompt() {
    renderer.setOrientation(initialOrientation_);
    const int w = renderer.getScreenWidth();
    const auto& m = UITheme::getInstance().getMetrics();
    renderer.clearScreen();
    GUI.drawHeader(renderer, Rect{0, m.topPadding, w, m.headerHeight}, appName_.c_str(), "Permissions");

    int y = m.topPadding + m.headerHeight + 30;
    const int lh = renderer.getLineHeight(UI_12_FONT_ID);
    for (const auto& line : renderer.wrappedText(UI_12_FONT_ID, "This app asks to:", w - 64, 2)) {
      renderer.drawText(UI_12_FONT_ID, 32, y, line.c_str(), true, EpdFontFamily::BOLD);
      y += lh + 4;
    }
    y += 10;
    for (const auto& perm : pendingPermissions_) {
      const std::string text = std::string("- ") + app_permissions::describe(perm);
      for (const auto& line : renderer.wrappedText(UI_12_FONT_ID, text.c_str(), w - 72, 3)) {
        renderer.drawText(UI_12_FONT_ID, 36, y, line.c_str(), true);
        y += lh + 2;
      }
      y += 10;
    }
    y += 10;
    const char* note = "Allow only apps you trust. Your answer is remembered for this app.";
    for (const auto& line : renderer.wrappedText(SMALL_FONT_ID, note, w - 64, 3)) {
      renderer.drawText(SMALL_FONT_ID, 32, y, line.c_str(), true);
      y += renderer.getLineHeight(SMALL_FONT_ID) + 2;
    }

    const auto labels = mappedInput.mapLabels("Deny", "Allow", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    renderer.displayBuffer();
  }

  void renderError(const char* msg) {
    renderer.setOrientation(initialOrientation_);
    int w = renderer.getScreenWidth();
    int h = renderer.getScreenHeight();
    const auto& m = UITheme::getInstance().getMetrics();

    renderer.clearScreen();
    GUI.drawHeader(renderer, Rect{0, m.topPadding, w, m.headerHeight}, appName_.c_str(), "Script Error");

    renderer.drawCenteredText(UI_12_FONT_ID, h / 2 - 40, "Application Error", true, EpdFontFamily::BOLD);
    if (msg) {
      auto lines = renderer.wrappedText(SMALL_FONT_ID, msg, w - 64, 5);
      int y = h / 2 - 10;
      for (const auto& line : lines) {
        renderer.drawCenteredText(SMALL_FONT_ID, y, line.c_str(), true);
        y += renderer.getLineHeight(SMALL_FONT_ID) + 2;
      }
    }

    const auto labels = mappedInput.mapLabels(tr(STR_BACK), tr(STR_SELECT), "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    renderer.displayBuffer();
  }
};
