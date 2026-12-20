#pragma once

#include <string>
#include <vector>

#include "GfxRenderer.h"
#include "MappedInputManager.h"
#include "activities/Activity.h"

// Bluetooth Keyboard (Applications): pair a BLE keyboard, pick its layout,
// forget old pairings, and try typing. The radio stays on while this screen
// is open; elsewhere it only runs while an app takes keys.
class BleKeyboardActivity : public Activity {
 public:
  BleKeyboardActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&& lock) override;
  bool preventAutoSleep() override { return true; }

 private:
  enum class Mode { Main, Scan };

  struct Row {
    enum class Kind { Layout, Pair, Paired, Device, Rescan } kind;
    std::string label;
    std::string addr;
  };

  void buildRows();
  void loopMain(int move, bool confirm, bool back);
  void loopScan(int move, bool confirm, bool back);
  void cycleLayout(int dir);
  void startScan();
  std::string stateSignature() const;

  Mode mode_ = Mode::Main;
  std::vector<Row> rows_;
  int selected_ = 0;
  std::string message_;
  std::string typed_;  // typing test line
  std::string forgetArmedAddr_;
  unsigned long lastPollMs_ = 0;
  std::string lastSignature_;
};
