#pragma once

#include <KeyEvent.h>

#include <atomic>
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
// password), and use the shell on the e-ink screen. Keys come from the
// keyboard router (USB serial or a BLE keyboard). The host list also sets the
// screen orientation and text size (/.crosssmudge/ssh/terminal.json).
//
// Device buttons while connected:
//   Up / Page back      scroll back through history
//   Down / Page forward scroll forward, back to the live screen
//   Confirm             Enter
//   Back                Esc
//   Left                full refresh (clears e-ink ghosting)
//   Left, held          copy mode
//   Confirm, held       paste the clipboard
//   Right twice         disconnect
//
// Keyboard: Ctrl+Shift+C copy mode, Ctrl+Shift+V paste, Ctrl+Shift+Plus and
// Ctrl+Shift+Minus text size, Ctrl+Shift+R rotate the screen. In copy mode the
// arrows (or Up/Down/Left/Right) move a cursor over the screen and history,
// Space or Confirm marks the start, Enter or Confirm again copies, Esc or Back
// leaves. Programs on the server can also copy with OSC 52 (tmux, vim).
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
  enum class Mode { List, ShowKey, Password, Passphrase, Terminal };
  // Steps of the device key passphrase screens.
  enum class PassStep { Unlock, Old, New, Confirm };
  enum class PassPurpose { Unlock, Create, Protect, Change };

  void reloadProfiles();
  void connect(const SshProfile& profile, const std::string& password);
  void startSession(const SshProfile& profile, const std::string& password);
  void endSession();
  void loopList();
  void loopShowKey();
  void loopPassword();
  void loopPassphrase();
  // Start a passphrase screen. connectAfter: connect to active_ when done.
  void askPassphrase(PassPurpose purpose, bool connectAfter);
  void submitPassphrase();  // runs the slow KDF work after "Working..." is drawn
  void leavePassphrase();
  void showDeviceKey();
  void loopTerminal();
  // Fit the grid to the font and orientation. keepContents: resize the
  // screen model instead of clearing it (a change during a session).
  void layoutTerminal(bool keepContents);
  void changeDisplay();  // apply prefs_ during a session and tell the server
  // Nerd Font support: a monospace .cpfont on the SD card replaces the
  // built-in proportional font while the terminal is open.
  bool loadTerminalFont();
  void unloadTerminalFont();
  bool prepareTerminalFont();  // false: glyphs could not be loaded
  void drawTerminalContents();
  void drawDisconnectedBanner();
  void drawButtonLabels();  // what the front buttons do right now

  // Copy mode and paste.
  void enterCopyMode();
  void handleCopyKey(const keyinput::KeyEvent& ev, bool& dirty);
  void moveCopyCursor(int dLine, int dCol);
  void copySelection();
  void pasteClipboard();
  bool inSelection(int line, int col) const;
  // Short message in the status bar in place of the connection status (copy
  // mode hints, "Copied ..."). Shown for a few seconds, or all through copy mode.
  void setNotice(const std::string& text);

  void renderList();
  void renderShowKey();
  void renderPassword();
  void renderPassphrase();
  void renderTerminal();

  // render() runs on its own task. Everything it reads (mode, strings, font,
  // grid, orientation, backend_) is changed under NestedRenderLock. Take that
  // before screenMutex_, never after: render() takes them in that order.
  Mode mode_ = Mode::List;
  std::vector<SshProfile> profiles_;
  std::string listError_;
  int selected_ = 0;
  // Host list rows after the saved hosts: device key, screen, text size,
  // button hints.
  static constexpr int kExtraRows = 4;
  TerminalPrefs prefs_;
  std::string publicKey_;

  SshProfile active_;
  std::string passwordInput_;
  // Passphrase screens. Inputs are wiped as soon as they are used.
  PassStep passStep_ = PassStep::Unlock;
  PassPurpose passPurpose_ = PassPurpose::Unlock;
  bool passConnectAfter_ = false;
  std::string passInput_;
  std::string passOld_;
  std::string passNew_;
  std::string passMessage_;
  unsigned long passBusySince_ = 0;  // 0 = not busy
  std::string lastStatus_;

  std::shared_ptr<TermBackend> backend_;  // an SSH session also holds a reference while its task runs
  std::unique_ptr<term::TermScreen> screen_;
  std::string output_;      // output being written to screen_, kept to reuse its memory
  std::mutex screenMutex_;  // the render task reads screen_ while loop() writes it
  bool copyMode_ = false;
  bool capsShown_ = false;                                     // Caps Lock state drawn in the status bar
  TermBackend::State loggedState_ = TermBackend::State::Idle;  // last state logged / bannered
  int copyLine_ = 0;                                           // TermScreen history line / column
  int copyCol_ = 0;
  int anchorLine_ = -1;  // -1 = no mark yet
  int anchorCol_ = 0;
  std::string oscClip_;  // set by OSC 52 inside the screen lock, saved in loop()
  bool oscClipPending_ = false;
  std::string notice_;
  unsigned long noticeMs_ = 0;

  std::vector<uint32_t> frameGlyphs_[2];  // regular, bold; render() only, kept to reuse the memory
  int fontId_ = 0;
  SdCardFont* termFont_ = nullptr;  // owned; registered with the renderer as termFontId_
  int termFontId_ = 0;
  std::string termFontPath_;
  int cellW_ = 10;
  int cellH_ = 20;
  int originX_ = 0;
  int originY_ = 0;
  int statusY_ = 0;
  int bottomInset_ = 0;
  // Set by loop(), used by render().
  std::atomic<int> updatesSinceFull_{0};
  std::atomic<bool> fullRefreshNext_{false};
  GfxRenderer::ShownFrame shown_;  // render() only, or under the render lock
  void requestRenderWhenSettled(bool dirty);
  unsigned long lastRenderMs_ = 0;
  unsigned long pendingSinceMs_ = 0;  // when renderPending_ was set
  unsigned long lastOutputMs_ = 0;    // last bytes from the server
  unsigned long lastActivityMs_ = 0;  // last key or output
  bool renderPending_ = false;
  unsigned long disconnectArmedMs_ = 0;
  bool usedWifi_ = false;
  std::atomic<bool> fontFellBack_{false};  // set by render() when the SD font fails
  GfxRenderer::Orientation initialOrientation_ = GfxRenderer::Orientation::Portrait;
};
