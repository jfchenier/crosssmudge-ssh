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
// TOC entries sampled to see whether the TOC is nested. Each read is an SD
// seek, so a huge TOC is judged by its start rather than read in full.
constexpr int TOC_SCAN_LIMIT = 128;
// Nested entries are indented by the width of this text per level below the
// top one.
constexpr const char* INDENT_PER_LEVEL = "  ";
// Hard cap on the indent width, which sizes BLANK_INDENT below.
constexpr int MAX_INDENT_PX = 128;
// An all-blank 1-pixel-tall bitmap, given as a row's icon so the list moves
// the whole label block right by the icon's width. That indents every
// wrapped line, which leading spaces in the label cannot do.
constexpr uint8_t BLANK_INDENT[MAX_INDENT_PX / 8] = {};

int indentWidthPx(const fui::DrawTarget& target, const fui::TextStyle& labelStyle, const int level) {
  if (level <= 1) return 0;
  int perLevel = target.measureText(labelStyle.font, INDENT_PER_LEVEL, labelStyle).width;
  const int lineHeight = target.lineHeight(labelStyle.font);
  if (perLevel <= 0) perLevel = lineHeight / 2;
  // The list draws an icon as a square, so an indent wider than one line of
  // text would make a one-line row taller than its title needs. Deeper levels
  // stop indenting further at that width.
  return std::min({(level - 1) * perLevel, lineHeight, MAX_INDENT_PX});
}
}  // namespace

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
  nav.reset(std::max(currentTocIndex, 0));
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
  const auto tocItem = epub->getTocItem(nav.selected);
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
  self->nav.selected = event.value;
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
    const int rows = nav.inputPageRows();
    nav.requestScroll(swipe == MappedInputManager::SwipeDir::Up ? rows : -rows);
    requestUpdate();
    return;
  }

  const auto moveSelection = [this](const int index) {
    nav.requestSelection(index);
    requestUpdate();
  };
  buttonNavigator.onNextRelease(
      [this, totalItems, &moveSelection] { moveSelection(ButtonNavigator::nextIndex(nav.selected, totalItems)); });
  buttonNavigator.onPreviousRelease(
      [this, totalItems, &moveSelection] { moveSelection(ButtonNavigator::previousIndex(nav.selected, totalItems)); });
  // Holding Up/Down jumps a section in a nested TOC (a newspaper's sections),
  // or a page in a flat one.
  // The render task reads TOC entries from the same cache file, so scan for a
  // section under the render lock.
  const auto sectionJump = [this, totalItems](const int direction) {
    RenderLock lock(*this);
    return toc_section_jump::jump(nav.selected, totalItems, direction, sectionLevel, &tocLevelAt, this);
  };
  buttonNavigator.onNextContinuous([this, totalItems, &moveSelection, &sectionJump] {
    moveSelection(hasSections ? sectionJump(1)
                              : ButtonNavigator::nextPageIndex(nav.selected, totalItems, nav.inputPageRows()));
  });
  buttonNavigator.onPreviousContinuous([this, totalItems, &moveSelection, &sectionJump] {
    moveSelection(hasSections ? sectionJump(-1)
                              : ButtonNavigator::previousPageIndex(nav.selected, totalItems, nav.inputPageRows()));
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

  if (!tocScanned) scanToc();

  const int totalItems = getTotalItems();
  FilenameUiFontScope fonts(uiTarget, renderer);
  fui::ListProps props;
  props.labelText = screen.theme().bodyText;
  // Indent spacers (see BLANK_INDENT) sit flush against the label, and each
  // row's spacer width is its own indent.
  props.textGap = 0;
  props.iconSize = 0;
  // A one-line title keeps the compact row height. Fixing the padding around
  // the text makes each extra line add exactly one line height to its own row.
  configureUiList(props, screen.theme(), screen.body());
  props.rowPaddingY =
      static_cast<int16_t>(std::max(0, (props.rowHeight - screen.target().lineHeight(props.labelText.font)) / 2));
  props.labelText.maxLines = MAX_TITLE_LINES;
  props.rowProvider = &EpubReaderChapterSelectionActivity::provideRow;
  props.rowProviderCtx = this;
  props.count = static_cast<uint16_t>(totalItems);
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;

  // The nav first estimates the page from one-line rows, which can move the
  // viewport even though the selection was already on screen. Keep it still
  // when the last measured page still holds the selection.
  const int previousTop = nav.top;
  const int previousRows = nav.trusts(totalItems) ? nav.drawnRows : 0;
  screen.syncListViewport(nav, props, totalItems);
  if (nav.followPending && props.selectedIndex >= previousTop && props.selectedIndex < previousTop + previousRows) {
    nav.top = previousTop;
    props.topIndex = static_cast<uint16_t>(previousTop);
  }
  screen.list(props);
}

void EpubReaderChapterSelectionActivity::provideRow(void* ctx, const uint16_t index, fui::ListItem& item) {
  auto* self = static_cast<EpubReaderChapterSelectionActivity*>(ctx);
  auto tocItem = self->epub->getTocItem(index);
  self->rowLabel = std::move(tocItem.title);
  item.label = self->rowLabel.c_str();
  item.actionValue = static_cast<int16_t>(index);
  const int indent = indentWidthPx(self->uiTarget, self->app.theme().bodyText, tocItem.level);
  if (indent > 0) {
    item.icon.data = BLANK_INDENT;
    item.icon.width = static_cast<uint16_t>(indent);
    item.icon.height = 1;
    item.icon.progmem = false;
  }
}

void EpubReaderChapterSelectionActivity::scanToc() {
  tocScanned = true;
  const int count = std::min(getTotalItems(), TOC_SCAN_LIMIT);
  int minLevel = 0;
  int maxLevel = 0;
  for (int i = 0; i < count; ++i) {
    const int level = tocLevelAt(this, i);
    if (minLevel == 0 || level < minLevel) minLevel = level;
    if (level > maxLevel) maxLevel = level;
  }
  hasSections = maxLevel > minLevel;
  sectionLevel = minLevel > 0 ? minLevel : 1;
  LOG_DBG("CHAP", "TOC scan: %d entries, sections=%d level=%d", count, hasSections ? 1 : 0, sectionLevel);
}

int EpubReaderChapterSelectionActivity::tocLevelAt(void* ctx, const int index) {
  const int level = static_cast<EpubReaderChapterSelectionActivity*>(ctx)->epub->getTocItem(index).level;
  return level > 0 ? level : 1;
}

void EpubReaderChapterSelectionActivity::render(RenderLock&&) {
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  const Rect header = TouchHeaderBackButton::headerRect(renderer, mappedInput, safe);
  uiReady = false;
  // Taller rows can leave the selection below the last row drawn. The list then
  // moves the viewport and asks for another pass; each pass gets closer to it.
  for (int pass = 0; pass < 8; ++pass) {
    renderer.clearScreen();
    if (mappedInput.hasTouchHardware()) {
      TouchHeaderBackButton::draw(renderer, uiTarget, header, tr(STR_SELECT_CHAPTER), true);
    } else {
      GUI.drawHeader(renderer, header, tr(STR_SELECT_CHAPTER), nullptr, true);
    }
    renderUiApp(app, uiTarget);
    if (!nav.consumeRebuildNeeded()) break;
  }
  uiReady = true;
  const auto labels =
      mappedInput.mapLabels(mappedInput.withBackArrow(tr(STR_BACK)), tr(STR_SELECT), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4, true);
  renderer.displayBuffer();
}
