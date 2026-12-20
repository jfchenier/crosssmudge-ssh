#pragma once

#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "GfxRenderer.h"
#include "MappedInputManager.h"
#include "SshProfile.h"
#include "TermBackend.h"
#include "TermScreen.h"
#include "activities/Activity.h"

class SdCardFont;

// SSH Terminal: pick a saved host, log in with the device key (or a typed
// password), and use the shell on the e-ink screen in landscape. Keys come
// from the keyboard router (USB serial today, a BLE keyboard later).
//
// Device buttons while connected:
//   Up / Page back      scroll back through history
//   Down / Page forward scroll forward, back to the live screen
//   Confirm             Enter
//   Back                Esc
//   Left                full refresh (clears e-ink ghosting)
//   Right twice         disconnect
class SshTerminalActivity : public Activity {
 public:
  SshTerminalActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);
  ~SshTerminalActivity() override;

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&& lock) override;
  bool preventAutoSleep() override { return mode_ == Mode::Terminal; }

 private:
  enum class Mode { List, ShowKey, Password, Terminal };

  void reloadProfiles();
  void connect(const SshProfile& profile, const std::string& password);
  void startSession(const SshProfile& profile, const std::string& password);
  void endSession();
  void loopList();
  void loopShowKey();
  void loopPassword();
  void loopTerminal();
  void layoutTerminal();
  // Nerd Font support: a monospace .cpfont on the SD card replaces the
  // built-in proportional font while the terminal is open.
  bool loadTerminalFont();
  void unloadTerminalFont();
  void drawTerminalContents();

  void renderList();
  void renderShowKey();
  void renderPassword();
  void renderTerminal();

  Mode mode_ = Mode::List;
  std::vector<SshProfile> profiles_;
  std::string listError_;
  int selected_ = 0;
  std::string publicKey_;

  SshProfile active_;
  std::string passwordInput_;
  std::string lastStatus_;

  std::unique_ptr<TermBackend> backend_;
  std::unique_ptr<term::TermScreen> screen_;
  std::mutex screenMutex_;  // the render task reads screen_ while loop() writes it
  int fontId_ = 0;
  SdCardFont* termFont_ = nullptr;  // owned; registered with the renderer as termFontId_
  int termFontId_ = 0;
  int cellW_ = 10;
  int cellH_ = 20;
  int originY_ = 0;
  int updatesSinceFull_ = 0;
  bool fullRefreshNext_ = false;
  unsigned long lastRenderMs_ = 0;
  bool renderPending_ = false;
  unsigned long disconnectArmedMs_ = 0;
  bool usedWifi_ = false;
  GfxRenderer::Orientation initialOrientation_ = GfxRenderer::Orientation::Portrait;
};
