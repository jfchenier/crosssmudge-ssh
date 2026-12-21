#include "EpubReaderChapterSelectionActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>

#include <algorithm>

#include "FilenameFontSystem.h"
#include "MappedInputManager.h"
#include "TocSectionJump.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "components/UIThemeTokens.h"
#include "components/UiAppHelpers.h"
#include "util/InputReleaseGuard.h"

namespace fui = freeink::ui;

namespace {
constexpr fui::ActionId ACTION_ROW = 1;
// TOC entries sampled to choose the row layout. Each read is an SD seek, so a
// huge TOC is judged by its start rather than read in full.
constexpr int TOC_SCAN_LIMIT = 128;
constexpr size_t INDENT_SPACES_PER_LEVEL = 2;
}

EpubReaderChapterSelectionActivity::EpubReaderChapterSelectionActivity(GfxRenderer& renderer,
                                                                       MappedInputManager& mappedInput,
                                                                       const std::shared_ptr<Epub>& epub,
                                                                       const std::string& epubPath,
                                                                       const int currentTocIndex)
    : Activity("EpubReaderChapterSelection", renderer, mappedInput),
      epub(epub),
      epubPath(epubPath),
      currentTocIndex(currentTocIndex),
      uiTarget(makeUiTarget(renderer)),
      app(uiTarget, uiTarget.deviceContext()) {}

int EpubReaderChapterSelectionActivity::getTotalItems() const { return epub->getTocItemsCount(); }

void EpubReaderChapterSelectionActivity::onEnter() {
  Activity::onEnter();
  {
    RenderLock lock(*this);
    filenameFontSystem.ensureLoaded(renderer);
  }
  ignoreInitialUpRelease = mappedInput.isPhysicalPressed(MappedInputManager::Button::Up);
  ignoreInitialDownRelease = mappedInput.isPhysicalPressed(MappedInputManager::Button::Down);
  mappedInput.setReaderTouchscreenOverride(true);

  // epub is a required collaborator: the caller dereferences it before constructing
  // this activity, and loop()/render() use it unguarded on every frame.
  selectorIndex = currentTocIndex;
  if (selectorIndex < 0) selectorIndex = 0;
  topIndex = 0;
  visibleRows = 1;
  initialViewportPending = true;
  tocScanned = false;
  uiReady = false;
  applySharedUiTheme(app, uiTarget);
  app.on(ACTION_ROW, &EpubReaderChapterSelectionActivity::onRowEvent, this);
  app.setScreen(&EpubReaderChapterSelectionActivity::chapterScreen, this);
  requestUpdate();
}

void EpubReaderChapterSelectionActivity::onExit() {
  mappedInput.setReaderTouchscreenOverride(false);
  Activity::onExit();
}

void EpubReaderChapterSelectionActivity::selectChapter() {
  const auto tocItem = epub->getTocItem(selectorIndex);
  if (tocItem.spineIndex < 0) {
    ActivityResult result;
    result.isCancelled = true;
    setResult(std::move(result));
  } else {
    setResult(ChapterResult{tocItem.spineIndex, tocItem.anchor});
  }
  finish();
}

void EpubReaderChapterSelectionActivity::onRowEvent(const fui::ActionEvent& event, void* user) {
  auto* self = static_cast<EpubReaderChapterSelectionActivity*>(user);
  if (event.value < 0 || event.value >= self->getTotalItems()) return;
  self->selectorIndex = event.value;
  self->app.clearTapFlash();
  self->selectChapter();
}

void EpubReaderChapterSelectionActivity::loop() {
  // A held side shortcut opens this list before its release. Keep that hold
  // from scrolling the new list or selecting a different chapter.
  if (InputReleaseGuard::consumeInitialRelease(mappedInput, MappedInputManager::Button::Up, ignoreInitialUpRelease) ||
      InputReleaseGuard::consumeInitialRelease(mappedInput, MappedInputManager::Button::Down,
                                               ignoreInitialDownRelease)) {
    return;
  }

  const int totalItems = getTotalItems();
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  const Rect header = TouchHeaderBackButton::headerRect(renderer, mappedInput, safe);
  if (TouchHeaderBackButton::wasTapped(mappedInput, header) ||
      mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    ActivityResult result;
    result.isCancelled = true;
    setResult(std::move(result));
    finish();
    return;
  }

  if (uiReady) {
    const fui::InputSnapshot snap = touchSnapshotFrom(mappedInput);
    if (snap.touchPressed || snap.touchReleased) {
      const auto event = app.route(snap);
      if (app.invalidated()) requestUpdate();
      if (event) return;
    }
  }

  const auto swipe = mappedInput.wasSwipe();
  if (swipe == MappedInputManager::SwipeDir::Up || swipe == MappedInputManager::SwipeDir::Down) {
    const int delta = swipe == MappedInputManager::SwipeDir::Up ? visibleRows : -visibleRows;
    const int next = scrollListBy(topIndex, delta, visibleRows, totalItems);
    if (next != topIndex) {
      topIndex = next;
      requestUpdate();
    }
    return;
  }

  const auto moveSelection = [this, totalItems](const int index) {
    selectorIndex = index;
    topIndex = followListSelection(selectorIndex, topIndex, visibleRows, totalItems);
    requestUpdate();
  };
  buttonNavigator.onNextRelease(
      [this, totalItems, &moveSelection] { moveSelection(ButtonNavigator::nextIndex(selectorIndex, totalItems)); });
  buttonNavigator.onPreviousRelease(
      [this, totalItems, &moveSelection] { moveSelection(ButtonNavigator::previousIndex(selectorIndex, totalItems)); });
  // Holding Up/Down jumps a section in a nested TOC (a newspaper's sections),
  // or a page in a flat one.
  // The render task reads TOC entries from the same cache file, so scan for a
  // section under the render lock.
  const auto sectionJump = [this, totalItems](const int direction) {
    RenderLock lock(*this);
    return toc_section_jump::jump(selectorIndex, totalItems, direction, sectionLevel, &tocLevelAt, this);
  };
  buttonNavigator.onNextContinuous([this, totalItems, &moveSelection, &sectionJump] {
    moveSelection(hasSections ? sectionJump(1)
                              : ButtonNavigator::nextPageIndex(selectorIndex, totalItems, visibleRows));
  });
  buttonNavigator.onPreviousContinuous([this, totalItems, &moveSelection, &sectionJump] {
    moveSelection(hasSections ? sectionJump(-1)
                              : ButtonNavigator::previousPageIndex(selectorIndex, totalItems, visibleRows));
  });

  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) selectChapter();
}

void EpubReaderChapterSelectionActivity::chapterScreen(UiApp::ScreenType& screen, void* user) {
  static_cast<EpubReaderChapterSelectionActivity*>(user)->buildChapterScreen(screen);
}

void EpubReaderChapterSelectionActivity::buildChapterScreen(UiApp::ScreenType& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  setUiContentMargin(screen, renderer,
                     fui::Insets{static_cast<int16_t>(TouchHeaderBackButton::contentTop(renderer, mappedInput, safe.y)),
                                 static_cast<int16_t>(renderer.getScreenWidth() - safe.x - safe.width),
                                 static_cast<int16_t>(renderer.getScreenHeight() - safe.y - safe.height),
                                 static_cast<int16_t>(safe.x)});
  screen.spacer(static_cast<int16_t>(metrics.verticalSpacing));

  const int totalItems = getTotalItems();
  FilenameUiFontScope fonts(uiTarget, renderer);
  fui::ListProps props;
  props.labelText = screen.theme().bodyText;
  if (!tocScanned) {
    const int sideSpace = 2 * (metrics.listInset + metrics.listSidePadding) + metrics.listScrollWidth;
    scanToc(screen.target(), props.labelText, screen.body().width - sideSpace);
  }
  // Wrapped rows start from the subtitle row height (which fits two lines)
  // and add one line height per extra line, so every row stays the same
  // height and the page-size estimate below stays exact.
  props.labelText.maxLines = rowLines;
  const auto rowType = rowLines > 1 ? UiListRowType::WithSubtitle : UiListRowType::SingleLine;
  if (rowLines > 2) {
    const int twoLineHeight = std::max<int>(uiListRowHeight(screen.theme(), rowType), screen.theme().rowHeight);
    props.rowHeight =
        static_cast<int16_t>(twoLineHeight + (rowLines - 2) * screen.target().lineHeight(props.labelText.font));
  }
  const auto rows = configureUiList(props, screen.theme(), screen.body(), rowType);
  visibleRows = rows > 0 ? rows : 1;
  topIndex = initialViewportPending ? followListSelection(selectorIndex, 0, visibleRows, totalItems)
                                    : scrollListBy(topIndex, 0, visibleRows, totalItems);
  initialViewportPending = false;

  const size_t drawCount =
      std::min({static_cast<size_t>(visibleRows), CHAPTER_WINDOW_SIZE, static_cast<size_t>(totalItems - topIndex)});
  for (size_t i = 0; i < drawCount; ++i) {
    const auto item = epub->getTocItem(topIndex + static_cast<int>(i));
    const size_t indent = item.level > 0 ? static_cast<size_t>(item.level - 1) * INDENT_SPACES_PER_LEVEL : 0;
    labelWindow[i].clear();
    // Wrapped labels drop leading spaces, so indent wrapped rows with
    // no-break spaces to keep articles visibly nested under their section.
    for (size_t s = 0; s < indent; ++s) labelWindow[i] += rowLines > 1 ? "\u00A0" : " ";
    labelWindow[i] += item.title;
    itemWindow[i] = fui::ListItem{};
    itemWindow[i].label = labelWindow[i].c_str();
    itemWindow[i].actionValue = static_cast<int16_t>(topIndex + static_cast<int>(i));
  }

  props.items = itemWindow.data();
  props.count = static_cast<uint16_t>(drawCount);
  props.selectedIndex = static_cast<int16_t>(selectorIndex - topIndex);
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;
  props.topIndex = 0;
  props.partialTrailingRow = false;
  screen.list(props);
  fui::drawListScrollIndicator(screen.target(), screen.body(), static_cast<size_t>(totalItems), visibleRows, topIndex,
                               screen.theme().listScrollWidth, screen.theme().listScrollSide,
                               screen.theme().listScrollInset);
}

void EpubReaderChapterSelectionActivity::scanToc(const fui::DrawTarget& target, const fui::TextStyle& labelStyle,
                                                 const int labelWidth) {
  tocScanned = true;
  rowLines = 1;
  hasSections = false;
  const int count = std::min(getTotalItems(), TOC_SCAN_LIMIT);
  int minLevel = 0;
  int maxLevel = 0;
  for (int i = 0; i < count; ++i) {
    const auto item = epub->getTocItem(i);
    const int level = item.level > 0 ? item.level : 1;
    if (minLevel == 0 || level < minLevel) minLevel = level;
    if (level > maxLevel) maxLevel = level;
    if (rowLines < MAX_TITLE_LINES) {
      // Indent spaces are part of the label, so measure them too.
      const size_t indent = static_cast<size_t>(level - 1) * INDENT_SPACES_PER_LEVEL;
      std::string label(indent, ' ');
      label += item.title;
      if (target.measureText(labelStyle.font, label.c_str(), labelStyle).width > labelWidth) {
        // Count the lines it wraps to, capped at MAX_TITLE_LINES. Wrapped rows
        // indent with no-break spaces (see buildChapterScreen), so measure
        // that form: wrapping would drop plain leading spaces.
        label.clear();
        for (size_t s = 0; s < indent; ++s) label += "\u00A0";
        label += item.title;
        fui::TextStyle wrapped = labelStyle;
        wrapped.maxLines = MAX_TITLE_LINES;
        const int lineHeight = target.lineHeight(labelStyle.font);
        const int lines = lineHeight > 0
                              ? fui::measureWrappedText(target, label.c_str(), wrapped, labelWidth).height / lineHeight
                              : MAX_TITLE_LINES;
        rowLines = static_cast<uint8_t>(std::clamp(lines, 2, static_cast<int>(MAX_TITLE_LINES)));
      }
    }
  }
  hasSections = maxLevel > minLevel;
  sectionLevel = minLevel > 0 ? minLevel : 1;
  LOG_DBG("CHAP", "TOC scan: %d entries, lines=%d sections=%d level=%d", count, rowLines, hasSections ? 1 : 0,
          sectionLevel);
}

int EpubReaderChapterSelectionActivity::tocLevelAt(void* ctx, const int index) {
  const int level = static_cast<EpubReaderChapterSelectionActivity*>(ctx)->epub->getTocItem(index).level;
  return level > 0 ? level : 1;
}

void EpubReaderChapterSelectionActivity::render(RenderLock&&) {
  renderer.clearScreen();
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  const Rect header = TouchHeaderBackButton::headerRect(renderer, mappedInput, safe);
  if (mappedInput.hasTouchHardware()) {
    TouchHeaderBackButton::draw(renderer, uiTarget, header, tr(STR_SELECT_CHAPTER), true);
  } else {
    GUI.drawHeader(renderer, header, tr(STR_SELECT_CHAPTER), nullptr, true);
  }
  uiReady = false;
  renderUiApp(app, uiTarget);
  uiReady = true;
  const auto labels =
      mappedInput.mapLabels(mappedInput.withBackArrow(tr(STR_BACK)), tr(STR_SELECT), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4, true);
  renderer.displayBuffer();
}
