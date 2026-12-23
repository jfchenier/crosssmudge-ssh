#pragma once
#include <Epub.h>
#include <FreeInkApp.h>
#include <FreeInkUIGfxRenderer.h>

#include <atomic>
#include <memory>
#include <string>

#include "activities/Activity.h"
#include "util/ButtonNavigator.h"

class EpubReaderChapterSelectionActivity final : public Activity {
  using UiApp = freeink::ui::FreeInkApp<20, 4>;

  std::shared_ptr<Epub> epub;
  std::string epubPath;
  ButtonNavigator buttonNavigator;
  bool ignoreInitialUpRelease = false;
  bool ignoreInitialDownRelease = false;
  int currentTocIndex = 0;
  freeink::ui::GfxRendererTarget uiTarget;
  UiApp app;
  std::atomic<bool> uiReady{false};
  // Selection and viewport. Rows differ in height, so the list reports back how
  // many it really drew.
  freeink::ui::ListNav nav;
  // Each row is as tall as its own title needs, up to this many lines.
  static constexpr uint8_t MAX_TITLE_LINES = 3;
  // Decided on the first build from a sample of the TOC (see scanToc()):
  // holding Up/Down jumps between sections when the TOC is nested.
  bool tocScanned = false;
  bool hasSections = false;
  int sectionLevel = 1;
  // Deepest level in the sample; sets how far each level is indented.
  int deepestLevel = 1;
  // The list uses each row's title before asking for the next row.
  std::string rowLabel;

  static void chapterScreen(UiApp::ScreenType& screen, void* user);
  static void onRowEvent(const freeink::ui::ActionEvent& event, void* user);
  void buildChapterScreen(UiApp::ScreenType& screen);
  void selectChapter();
  static void provideRow(void* ctx, uint16_t index, freeink::ui::ListItem& item);
  void scanToc();
  static int tocLevelAt(void* ctx, int index);

  // Total TOC items count
  int getTotalItems() const;

 public:
  EpubReaderChapterSelectionActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                     const std::shared_ptr<Epub>& epub, const std::string& epubPath,
                                     int currentTocIndex);
  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool isReaderActivity() const override { return true; }
  bool allowPowerAsConfirmInReaderMode() const override { return true; }
};
