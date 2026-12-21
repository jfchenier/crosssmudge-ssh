#pragma once

#include <string>

#include "DailyPaper.h"
#include "activities/Activity.h"
#include "activities/ScreenTransitionRefresh.h"

/**
 * Fetches today's edition of the configured daily paper and opens it.
 *
 * Runs after a minimal network boot (like the OPDS browser): connect Wi-Fi,
 * work out today's date, download the newest edition to
 * "<folder>/<name> YYYY-MM-DD.epub" unless it is already there, delete
 * editions beyond the configured count, then restart straight into the reader
 * so the book opens with a clean heap.
 */
class DailyPaperActivity final : public Activity {
 public:
  explicit DailyPaperActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override { return state != State::ERROR; }

 private:
  enum class State : uint8_t { WIFI, WORKING, DOWNLOADING, ERROR };

  State state = State::WORKING;
  ScreenTransitionRefresh screenTransitionRefresh;
  daily_paper::Config config;
  std::string statusMessage;
  std::string errorMessage;
  size_t downloadProgress = 0;
  size_t downloadTotal = 0;
  // Set by the Wi-Fi result callback; loop() then does the blocking fetch so it
  // never runs inside the child activity's teardown.
  bool fetchPending = false;
  bool cancelRequested = false;

  void launchWifi();
  void fetchToday();
  void fail(const char* message);
  void openEdition(const std::string& path);
};
