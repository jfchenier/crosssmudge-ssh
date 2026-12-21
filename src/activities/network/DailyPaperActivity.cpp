#include "DailyPaperActivity.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <HalClock.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <WiFi.h>

#include <utility>

#include "CrossPointState.h"
#include "MappedInputManager.h"
#include "SilentRestart.h"
#include "activities/network/WifiSelectionActivity.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "network/HttpDownloader.h"
#include "util/BookCacheUtils.h"

namespace {
constexpr size_t kDownloadBufferSize = 2048;
constexpr int kProgressStepPercent = 5;
constexpr unsigned long kProgressMinUpdateMs = 5000;

bool wifiConnected() { return WiFi.status() == WL_CONNECTED && WiFi.localIP() != IPAddress(0, 0, 0, 0); }
}  // namespace

DailyPaperActivity::DailyPaperActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : Activity("DailyPaper", renderer, mappedInput) {}

void DailyPaperActivity::onEnter() {
  Activity::onEnter();
  state = State::WORKING;
  statusMessage = tr(STR_CHECKING_WIFI);
  errorMessage.clear();
  fetchPending = false;
  cancelRequested = false;
  requestUpdate();

  if (!daily_paper::loadConfig(config)) {
    fail(tr(STR_DAILY_PAPER_CONFIG_ERROR));
    return;
  }
#ifdef SIMULATOR
  // The desktop build has no Wi-Fi to join; fetch over the host's network.
  fetchPending = true;
#else
  if (wifiConnected()) {
    fetchPending = true;
  } else {
    launchWifi();
  }
#endif
}

void DailyPaperActivity::onExit() {
  Activity::onExit();
#ifndef SIMULATOR
  if (WiFi.getMode() != WIFI_MODE_NULL) {
    WiFi.disconnect(false);
    delay(30);
  }
  // Launched from a minimal network boot: reboot into the full app state.
  silentRestart();
#endif
}

void DailyPaperActivity::launchWifi() {
  state = State::WIFI;
  requestUpdate();
  startActivityForResult(std::make_unique<WifiSelectionActivity>(renderer, mappedInput),
                         [this](const ActivityResult& result) {
                           if (result.isCancelled) {
                             fail(tr(STR_CONNECTION_FAILED));
                             return;
                           }
                           state = State::WORKING;
                           statusMessage = tr(STR_LOADING);
                           fetchPending = true;
                           requestUpdate();
                         });
}

void DailyPaperActivity::fail(const char* message) {
  state = State::ERROR;
  errorMessage = message;
  requestUpdate();
}

void DailyPaperActivity::loop() {
  if (state == State::WIFI) return;

  if (state == State::ERROR) {
    if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
      if (config.url.empty() && !daily_paper::loadConfig(config)) {
        fail(tr(STR_DAILY_PAPER_CONFIG_ERROR));
      } else if (wifiConnected()) {
        state = State::WORKING;
        fetchPending = true;
        requestUpdate();
      } else {
        launchWifi();
      }
    } else if (mappedInput.wasReleased(MappedInputManager::Button::Back) ||
               TouchHeaderBackButton::wasTapped(mappedInput, renderer)) {
      onGoHome();
    }
    return;
  }

  if (state == State::WORKING && mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    onGoHome();
    return;
  }

  if (fetchPending) {
    fetchPending = false;
    // Paint the status first; the fetch below blocks the loop.
    if (requestUpdateAndWait() != RequestUpdateResult::Rendered) requestUpdate(true);
    fetchToday();
  }
}

void DailyPaperActivity::fetchToday() {
  daily_paper::Date date;
  if (!daily_paper::today(date)) {
#ifndef SIMULATOR
    // No RTC on this device or it was never set: ask NTP, which sets the
    // system clock that today() falls back to.
    halClock.syncSystemTimeFromNTP();
#endif
    if (!daily_paper::today(date)) {
      fail(tr(STR_DAILY_PAPER_NO_DATE));
      return;
    }
  }

  const std::string path = daily_paper::editionPath(config.folder, config.name, date);
  if (Storage.exists(path.c_str())) {
    LOG_INF("PAPER", "Today's edition already on SD: %s", path.c_str());
    openEdition(path);
    return;
  }

  if (!Storage.exists(config.folder.c_str()) && !Storage.mkdir(config.folder.c_str())) {
    LOG_ERR("PAPER", "Could not create folder %s", config.folder.c_str());
    fail(tr(STR_DOWNLOAD_FAILED));
    return;
  }

  // Download beside the final name and rename on success, so an interrupted
  // transfer never looks like a complete edition.
  const std::string partPath = path + ".part";
  Storage.remove(partPath.c_str());

  state = State::DOWNLOADING;
  statusMessage = config.name;
  downloadProgress = downloadTotal = 0;
  cancelRequested = false;
  requestUpdate(true);

  const auto pollCancel = [this] {
    mappedInput.update();
    if (mappedInput.wasReleased(MappedInputManager::Button::Back) || mappedInput.wasHomeGesture()) {
      cancelRequested = true;
    }
    return cancelRequested;
  };
  HttpDownloader::DownloadOptions options;
  options.shouldCancel = pollCancel;
  options.bufferSize = kDownloadBufferSize;
  options.transport = HttpDownloader::Transport::WOLFSSL;

  int lastPercent = -1;
  unsigned long lastUpdateMs = 0;
  LOG_INF("PAPER", "Downloading today's edition to %s", path.c_str());
  const auto result = HttpDownloader::downloadToFile(
      config.url, partPath,
      [this, &lastPercent, &lastUpdateMs](const size_t downloaded, const size_t total) {
        downloadProgress = downloaded;
        downloadTotal = total;
        const int percent = total > 0 ? static_cast<int>(static_cast<uint64_t>(downloaded) * 100 / total) : 0;
        const unsigned long now = millis();
        if (lastPercent < 0 || percent >= 100 || percent >= lastPercent + kProgressStepPercent ||
            now - lastUpdateMs >= kProgressMinUpdateMs) {
          lastPercent = percent;
          lastUpdateMs = now;
          requestUpdate(true);
        }
      },
      &cancelRequested, config.username, config.password, options);

  if (result == HttpDownloader::ABORTED) {
    Storage.remove(partPath.c_str());
    LOG_INF("PAPER", "Download cancelled");
    onGoHome();
    return;
  }
  if (result != HttpDownloader::OK || !Storage.rename(partPath.c_str(), path.c_str())) {
    LOG_ERR("PAPER", "Download failed (result=%d)", static_cast<int>(result));
    Storage.remove(partPath.c_str());
    fail(tr(STR_DOWNLOAD_FAILED));
    return;
  }

  // A stale cache from an earlier file with the same name would show the wrong book.
  clearBookCache(path);
  openEdition(path);
}

void DailyPaperActivity::openEdition(const std::string& path) {
  daily_paper::pruneEditions(config);
  state = State::WORKING;
  statusMessage = tr(STR_LOADING);
  requestUpdate();
#ifdef SIMULATOR
  activityManager.goToReader(path);
#else
  // Reboot straight into the reader: Wi-Fi leaves the heap fragmented, and the
  // reader wants large contiguous blocks.
  APP_STATE.openEpubPath = path;
  APP_STATE.saveToFile();
  silentRestartToReader();
#endif
}

void DailyPaperActivity::render(RenderLock&&) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int pageWidth = renderer.getScreenWidth();
  const int pageHeight = renderer.getScreenHeight();
  renderer.clearScreen();

  const Rect header = TouchHeaderBackButton::headerRect(renderer, mappedInput);
  GUI.drawHeader(renderer, header, tr(STR_TODAYS_PAPER));

  const int lineHeight = renderer.getLineHeight(UI_10_FONT_ID);
  const int centerY = (pageHeight - lineHeight) / 2;
  MappedInputManager::Labels labels;

  switch (state) {
    case State::ERROR: {
      renderer.drawCenteredText(UI_10_FONT_ID, centerY - lineHeight, tr(STR_ERROR_MSG), true, EpdFontFamily::BOLD);
      const Rect textArea{metrics.contentSidePadding, 0, pageWidth - metrics.contentSidePadding * 2, pageHeight};
      UITheme::drawCenteredWrappedText(renderer, textArea, UI_10_FONT_ID, centerY + metrics.verticalSpacing,
                                       errorMessage.c_str(), 3, true, EpdFontFamily::REGULAR, 2);
      labels = mappedInput.mapLabels(mappedInput.withBackArrow(tr(STR_BACK)), tr(STR_RETRY), "", "");
      break;
    }
    case State::DOWNLOADING: {
      renderer.drawCenteredText(UI_10_FONT_ID, centerY - lineHeight * 2, tr(STR_DOWNLOADING));
      renderer.drawCenteredText(UI_10_FONT_ID, centerY - lineHeight, statusMessage.c_str());
      if (downloadTotal > 0) {
        GUI.drawProgressBar(renderer,
                            Rect{metrics.contentSidePadding, centerY + metrics.verticalSpacing,
                                 pageWidth - metrics.contentSidePadding * 2, metrics.progressBarHeight},
                            downloadProgress, downloadTotal);
      }
      labels = mappedInput.mapLabels(tr(STR_CANCEL), "", "", "");
      break;
    }
    case State::WIFI:
    case State::WORKING:
      renderer.drawCenteredText(UI_10_FONT_ID, centerY, statusMessage.c_str());
      labels = mappedInput.mapLabels(mappedInput.withBackArrow(tr(STR_BACK)), "", "", "");
      break;
  }
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  renderer.displayBuffer(screenTransitionRefresh.modeFor(static_cast<uint8_t>(state)));
}
