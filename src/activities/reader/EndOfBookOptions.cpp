#include "EndOfBookOptions.h"

#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>
#include <iterator>

#include "AppCapabilities.h"
#include "BookOrbitCredentialStore.h"
#include "CrossPointSettings.h"
#include "ReaderUtils.h"
#include "components/UITheme.h"
#include "components/UIThemeTokens.h"
#include "components/UiAppHelpers.h"
#include "fontIds.h"
#include "network/BookRatings.h"
#include "util/ButtonNavigator.h"
#include "util/NextBookFinder.h"
#include "util/SeriesNextFinder.h"

#if CROSSINK_APP_BOOK_RATINGS
#include <KOReaderDocumentId.h>
#include <Logging.h>
#endif

namespace fui = freeink::ui;

namespace {
constexpr fui::ActionId ACTION_ROW = 1;

// Display name without the file extension, mirroring the file browser rows
std::string displayName(const std::string& filename) {
  const auto pos = filename.rfind('.');
  return filename.substr(0, pos);
}

// A five-pointed star's ten corners around its centre, outer and inner in turn from the top,
// in thousandths of the outer radius (inner radius 0.382). In flash.
constexpr int STAR_POINTS = 10;
constexpr int16_t STAR_X[STAR_POINTS] = {0, 225, 951, 363, 588, 0, -588, -363, -951, -225};
constexpr int16_t STAR_Y[STAR_POINTS] = {-1000, -309, -309, 118, 809, 382, 809, 118, -309, -309};
constexpr int STAR_COUNT = 5;
constexpr int QUARTERS_PER_STAR = 4;
// A Left or Right held this long on the star row moves a whole star instead of a quarter.
constexpr unsigned long WHOLE_STAR_HOLD_MS = 500;

// Fills the part of the star outline (xs, ys) left of cutX, one scanline at a time: a partly
// filled star of a half-star rating. Even-odd, as fillPolygon fills the whole star.
void fillStarLeftOf(GfxRenderer& renderer, const int* xs, const int* ys, const int cutX) {
  int top = ys[0];
  int bottom = ys[0];
  for (int i = 1; i < STAR_POINTS; ++i) {
    top = std::min(top, ys[i]);
    bottom = std::max(bottom, ys[i]);
  }
  for (int y = top; y <= bottom; ++y) {
    int crossings[STAR_POINTS];
    int count = 0;
    for (int i = 0, j = STAR_POINTS - 1; i < STAR_POINTS; j = i++) {
      // Edges that span this row's centre (half-open, so a shared corner counts once).
      if ((ys[i] * 2 > y * 2 + 1) == (ys[j] * 2 > y * 2 + 1)) continue;
      const float t = (y + 0.5f - ys[j]) / static_cast<float>(ys[i] - ys[j]);
      crossings[count++] = static_cast<int>(xs[j] + t * (xs[i] - xs[j]) + 0.5f);
    }
    std::sort(crossings, crossings + count);
    for (int k = 0; k + 1 < count; k += 2) {
      const int from = crossings[k];
      const int to = std::min(crossings[k + 1], cutX);
      if (to > from) renderer.fillRect(from, y, to - from, 1, true);
    }
  }
}
}  // namespace

EndOfBookOptions::EndOfBookOptions(GfxRenderer& renderer)
    : renderer(renderer), uiTarget(makeUiTarget(renderer)), app(uiTarget, uiTarget.deviceContext()) {}

void EndOfBookOptions::loadOnce(const std::string& currentBookPath) {
  if (isLoaded.load(std::memory_order_acquire)) {
    return;
  }
  folder = FsHelpers::extractFolderPath(currentBookPath);
  names = NextBookFinder::findNextBooks(currentBookPath, MAX_SUGGESTIONS);
  std::string seriesNextTitle;
  if (FsHelpers::hasEpubExtension(currentBookPath)) {
    const SeriesNextFinder::Result next = SeriesNextFinder::find(currentBookPath);
    series = next.series;
    seriesNumber = next.seriesIndex;
    seriesNextPath = next.nextPath;
    seriesNextTitle = next.nextTitle;
    if (!next.nextPath.empty()) {
      seriesRow = SeriesRow::OnCard;
      // The next in series is the row above, not a folder suggestion as well.
      names.erase(std::remove_if(names.begin(), names.end(),
                                 [this](const std::string& name) { return fullPathOf(name) == seriesNextPath; }),
                  names.end());
    } else if (!next.series.empty() && BOOKORBIT_STORE.hasCredentials()) {
      seriesRow = SeriesRow::Download;
    }
  }
#if CROSSINK_APP_BOOK_RATINGS
  // A book BookOrbit can know: its rating follows its content hash, wherever the file goes.
  if (FsHelpers::hasEpubExtension(currentBookPath) && BOOKORBIT_STORE.hasCredentials()) {
    bookHash = KOReaderDocumentId::calculate(currentBookPath);
    if (BookRatings::isHash(bookHash.c_str(), bookHash.size())) {
      ratingShown = true;
      bookPath = currentBookPath;
      const uint8_t saved = BookRatings::savedQuarters(bookHash);
      quarters.store(saved, std::memory_order_relaxed);
      starsSaved.store(saved > 0, std::memory_order_relaxed);
      savedValue.store(saved, std::memory_order_relaxed);
      askKeep.store(saved > 0, std::memory_order_relaxed);
      ratingKept.store(false, std::memory_order_relaxed);
      char text[BookRatings::STARS_TEXT_LENGTH + 1];
      LOG_INF("EOB", "Rate this book: %s stars on the card", BookRatings::formatStars(saved, text, sizeof(text)));
    }
  }
#endif
  selector.store(0, std::memory_order_relaxed);
  if (!names.empty() || seriesRow != SeriesRow::None || ratingShown) {
    rowLabels.reserve(names.size() + 2);
    if (seriesRow == SeriesRow::OnCard) {
      const std::string title =
          seriesNextTitle.empty() ? displayName(seriesNextPath.substr(seriesNextPath.rfind('/') + 1)) : seriesNextTitle;
      char label[160];
      snprintf(label, sizeof(label), tr(STR_EOB_NEXT_IN_SERIES_FORMAT), title.c_str());
      rowLabels.emplace_back(label);
    } else if (seriesRow == SeriesRow::Download) {
      rowLabels.emplace_back(tr(STR_EOB_GET_NEXT_IN_SERIES));
    }
    std::transform(names.begin(), names.end(), std::back_inserter(rowLabels), displayName);
    rowLabels.emplace_back(tr(STR_HOME));
    rowCount = static_cast<uint16_t>(rowLabels.size());
    for (uint16_t index = 0; index < rowCount; ++index) {
      rowItems[index].label = rowLabels[index].c_str();
      rowItems[index].actionValue = static_cast<int16_t>(index);
    }

    // One-time app setup on the render task, before the first render/route.
    applySharedUiTheme(app, uiTarget);
    app.on(ACTION_ROW, &EndOfBookOptions::onRowEvent, this);
    app.setScreen(&EndOfBookOptions::listScreen, this);
  }
  // Release-publish so the main task, which gates all access on isLoaded, never
  // observes a partially built list
  isLoaded.store(true, std::memory_order_release);
}

bool EndOfBookOptions::loaded() const { return isLoaded.load(std::memory_order_acquire); }

bool EndOfBookOptions::menuActive() const {
  return loaded() && (!names.empty() || seriesRow != SeriesRow::None || ratingShown);
}

int EndOfBookOptions::nextSelection(const int current, const bool forward) const {
  // The star row is the position before the list's first row; the cycle wraps both ways.
  const int first = ratingShown ? -1 : 0;
  const int last = static_cast<int>(rowCount) - 1;
  if (forward) return current >= last ? first : current + 1;
  return current <= first ? last : current - 1;
}

EndOfBookOptions::Layout EndOfBookOptions::layout() const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  Layout at{};
  at.titleY = safe.y + safe.height / 8;
  int below = at.titleY + renderer.getLineHeight(UI_12_FONT_ID) + metrics.verticalSpacing;
  if (ratingShown) {
    at.ratingLabelY = below + metrics.verticalSpacing;
    at.starsY = at.ratingLabelY + renderer.getLineHeight(UI_10_FONT_ID) + metrics.verticalSpacing;
    below = at.starsY + starSize() + metrics.verticalSpacing * 3;
  }
  at.subtitleY = below;
  at.listTop = at.subtitleY + renderer.getLineHeight(UI_10_FONT_ID) + metrics.verticalSpacing * 2;
  return at;
}

int EndOfBookOptions::starSize() const {
  // About two text lines tall: big enough to count at a glance on the panel.
  return std::max(20, renderer.getLineHeight(UI_12_FONT_ID) * 3 / 2);
}

int EndOfBookOptions::starsLeft() const {
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  const int size = starSize();
  const int gap = size / 3;
  const int width = STAR_COUNT * size + (STAR_COUNT - 1) * gap;
  return safe.x + (safe.width - width) / 2;
}

bool EndOfBookOptions::keepingRating() const {
  const uint8_t saved = savedValue.load(std::memory_order_relaxed);
  return saved > 0 && quarters.load(std::memory_order_relaxed) == saved;
}

void EndOfBookOptions::saveStars() {
#if CROSSINK_APP_BOOK_RATINGS
  askKeep.store(false, std::memory_order_relaxed);
  if (keepingRating()) {
    // The rating it already had: kept as it is, nothing to send.
    ratingKept.store(true, std::memory_order_relaxed);
    starsSaved.store(true, std::memory_order_relaxed);
    char text[BookRatings::STARS_TEXT_LENGTH + 1];
    LOG_INF("EOB", "Rate this book: kept %s stars",
            BookRatings::formatStars(savedValue.load(std::memory_order_relaxed), text, sizeof(text)));
    return;
  }
  const uint8_t picked = quarters.load(std::memory_order_relaxed);
  if (BookRatings::saveQuarters(bookHash, bookPath, picked)) {
    starsSaved.store(true, std::memory_order_relaxed);
    savedValue.store(picked, std::memory_order_relaxed);
    ratingKept.store(false, std::memory_order_relaxed);
  }
#endif
}

void EndOfBookOptions::drawStarRow(GfxRenderer& renderer, const Layout& at) const {
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  const bool saved = starsSaved.load(std::memory_order_relaxed);
  const char* label = ratingKept.load(std::memory_order_relaxed) ? tr(STR_EOB_RATING_KEPT)
                      : askKeep.load(std::memory_order_relaxed)  ? tr(STR_EOB_KEEP_RATING)
                      : saved                                    ? tr(STR_EOB_RATING_SAVED)
                                                                 : tr(STR_EOB_RATE_THIS_BOOK);
  UITheme::drawCenteredText(renderer, safe, UI_10_FONT_ID, at.ratingLabelY, label);
  const int size = starSize();
  const int gap = size / 3;
  const int radius = size / 2;
  const int left = starsLeft();
  const int filled = quarters.load(std::memory_order_relaxed);
  for (int star = 0; star < STAR_COUNT; ++star) {
    const int centreX = left + star * (size + gap) + radius;
    const int centreY = at.starsY + radius + radius / 10;  // the star's points sit low; centre it
    int xs[STAR_POINTS];
    int ys[STAR_POINTS];
    for (int i = 0; i < STAR_POINTS; ++i) {
      xs[i] = centreX + STAR_X[i] * radius / 1000;
      ys[i] = centreY + STAR_Y[i] * radius / 1000;
    }
    // This star's share of the rating, in quarters: full, empty, or filled from the left.
    const int part = std::clamp(filled - star * QUARTERS_PER_STAR, 0, QUARTERS_PER_STAR);
    if (part == QUARTERS_PER_STAR) {
      renderer.fillPolygon(xs, ys, STAR_POINTS, true);
      continue;
    }
    if (part > 0) {
      const int starLeft = centreX - radius * 951 / 1000;
      const int starWidth = radius * 951 * 2 / 1000;
      fillStarLeftOf(renderer, xs, ys, starLeft + starWidth * part / QUARTERS_PER_STAR);
    }
    for (int i = 0; i < STAR_POINTS; ++i) {
      const int next = (i + 1) % STAR_POINTS;
      renderer.drawLine(xs[i], ys[i], xs[next], ys[next], 2, true);
    }
  }
  if (selector.load(std::memory_order_relaxed) < 0) {
    // The star row has the focus: a frame around the label and the stars.
    const int pad = std::max(4, gap / 2);
    const int width = STAR_COUNT * size + (STAR_COUNT - 1) * gap;
    const int top = at.ratingLabelY - pad;
    const int height = at.starsY + size - at.ratingLabelY + pad * 2;
    renderer.drawRoundedRect(left - pad * 2, top, width + pad * 4, height, 2, pad, true);
  }
}

std::string EndOfBookOptions::fullPathOf(const std::string& name) const {
  return folder == "/" ? "/" + name : folder + "/" + name;
}

std::string EndOfBookOptions::fullPath(const size_t index) const {
  if (index >= names.size()) {
    return {};
  }
  return fullPathOf(names[index]);
}

EndOfBookOptions::Action EndOfBookOptions::rowAction(const size_t row, std::string* openPath) const {
  if (row < seriesRows()) {
    if (seriesRow == SeriesRow::Download) return Action::GetNextInSeries;
    if (openPath) *openPath = seriesNextPath;
    return Action::OpenBook;
  }
  const size_t book = row - seriesRows();
  if (book < names.size()) {
    if (openPath) *openPath = fullPath(book);
    return Action::OpenBook;
  }
  return Action::GoHome;  // the "Home" row
}

void EndOfBookOptions::onRowEvent(const fui::ActionEvent& event, void* user) {
  auto* self = static_cast<EndOfBookOptions*>(user);
  if (event.value < 0 || event.value >= static_cast<int16_t>(self->rowCount)) return;
  self->selector.store(event.value, std::memory_order_relaxed);
  // The tapped row leaves this screen (open book or home); a lingering flash
  // would gray an unrelated element on the next render.
  self->app.clearTapFlash();
}

EndOfBookOptions::Action EndOfBookOptions::handleMenuInput(const MappedInputManager& input, std::string* openPath) {
  // Touch goes through the FreeInkApp: render() registered the row hit rects;
  // route the snapshot and consume the dispatched row from the returned event.
  if (uiReady.load(std::memory_order_acquire)) {
    const fui::InputSnapshot snap = touchSnapshotFrom(input);
    if (ratingShown && snap.touchReleased) {
      // A tap on a star rates the book at once: its left half gives half that star.
      const Layout at = layout();
      const int size = starSize();
      const int gap = size / 3;
      const int left = starsLeft();
      if (snap.touchY >= at.starsY && snap.touchY < at.starsY + size && snap.touchX >= left) {
        const int star = (snap.touchX - left) / (size + gap);
        const int within = (snap.touchX - left) % (size + gap);
        if (star < STAR_COUNT && within < size) {
          selector.store(-1, std::memory_order_relaxed);
          const int part = within * 2 < size ? BookRatings::STEP_QUARTERS : QUARTERS_PER_STAR;
          quarters.store(static_cast<uint8_t>(star * QUARTERS_PER_STAR + part), std::memory_order_relaxed);
          saveStars();
          return Action::Redraw;
        }
      }
    }
    if (snap.touchPressed || snap.touchReleased) {
      const auto event = app.route(snap);
      if (event.action == ACTION_ROW && event.value >= 0 && event.value < static_cast<int16_t>(rowCount)) {
        return rowAction(static_cast<size_t>(event.value), openPath);
      }
      if (app.invalidated()) {
        return Action::Redraw;
      }
    }
  }

  const int selectedIndex = selector.load(std::memory_order_relaxed);
  if (ratingShown && selectedIndex < 0) {
    // The star row: Left and Right pick half a star at a time (held, a whole star), Confirm
    // saves.
    if (input.wasReleased(MappedInputManager::Button::Confirm)) {
      saveStars();
      return Action::Redraw;
    }
    // 0 to 5 stars: no star is "no rating", which saving clears on BookOrbit too.
    const auto step = [this](const bool more, const bool whole) {
      quarters.store(BookRatings::stepQuarters(quarters.load(std::memory_order_relaxed), more, whole),
                     std::memory_order_relaxed);
      starsSaved.store(false, std::memory_order_relaxed);
      ratingKept.store(false, std::memory_order_relaxed);
      // Back on the stars it had: the row asks again whether to keep them.
      askKeep.store(keepingRating(), std::memory_order_relaxed);
    };
    // Held: a whole star at once, and another every WHOLE_STAR_HOLD_MS; the release then adds
    // nothing more.
    const bool holdingMore = input.isPressed(MappedInputManager::Button::Right);
    if (holdingMore || input.isPressed(MappedInputManager::Button::Left)) {
      const auto due = static_cast<uint8_t>(std::min<unsigned long>(input.getHeldTime() / WHOLE_STAR_HOLD_MS, 255));
      if (due > holdSteps) {
        holdSteps = due;
        step(holdingMore, true);
        return Action::Redraw;
      }
    }
    const bool more = input.wasReleased(MappedInputManager::Button::Right);
    if (more || input.wasReleased(MappedInputManager::Button::Left)) {
      const bool held = holdSteps > 0;
      holdSteps = 0;
      if (held) return Action::None;
      step(more, false);
      return Action::Redraw;
    }
  }
  if (input.wasReleased(MappedInputManager::Button::Confirm)) {
    return rowAction(static_cast<size_t>(std::max(selectedIndex, 0)), openPath);
  }

  // Short-press Back returns to the last page; a long press falls through to the
  // reader's own handler (file browser). Home is reached through the list's Home entry.
  if (input.wasReleased(MappedInputManager::Button::Back) && input.getHeldTime() < ReaderUtils::GO_HOME_MS) {
    return Action::LastPage;
  }

  // Suggestions are a menu: use spatial directions rather than reader page-turn actions. The
  // rows are the star row (when shown), the series row, the folder's books and "Home".
  if (input.wasReleased(MappedInputManager::Button::Up) || input.wasReleased(MappedInputManager::Button::Left)) {
    selector.store(nextSelection(selectedIndex, false), std::memory_order_relaxed);  // wraps to the bottom
    return Action::Redraw;
  }
  if (input.wasReleased(MappedInputManager::Button::Down) || input.wasReleased(MappedInputManager::Button::Right)) {
    selector.store(nextSelection(selectedIndex, true), std::memory_order_relaxed);  // wraps to the top
    return Action::Redraw;
  }
  return Action::None;
}

void EndOfBookOptions::listScreen(UiApp::ScreenType& screen, void* user) {
  static_cast<EndOfBookOptions*>(user)->buildListScreen(screen);
}

void EndOfBookOptions::buildListScreen(UiApp::ScreenType& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  // Same layout math as render(): the list band starts under the title, star row and
  // subtitle it draws, and stops above the button hints (the safe-area bottom edge).
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  const int listTop = layout().listTop;
  setUiContentMargin(
      screen, renderer,
      fui::Insets{static_cast<int16_t>(listTop),
                  static_cast<int16_t>(renderer.getScreenWidth() - (safe.x + safe.width)),
                  static_cast<int16_t>(renderer.getScreenHeight() - (safe.y + safe.height) + metrics.verticalSpacing),
                  static_cast<int16_t>(safe.x)});

  fui::ListProps props;
  props.items = rowItems.data();
  props.count = rowCount;
  props.selectedIndex = static_cast<int16_t>(selector.load(std::memory_order_relaxed));
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;  // physical buttons stay in handleMenuInput()
  screen.list(props);
}

void EndOfBookOptions::render(GfxRenderer& renderer, const MappedInputManager& input) {
  if (!menuActive()) {
    // No suggestions: the historical plain end screen. 3/8 of the screen height matches
    // the previous fixed position on the 480x800 panel and scales to other resolutions.
    renderer.drawCenteredText(UI_12_FONT_ID, renderer.getScreenHeight() * 3 / 8, tr(STR_END_OF_BOOK), true,
                              EpdFontFamily::BOLD);
    return;
  }

  // Suggestion menu: title, list (+ Home entry) and button hints. The hints are drawn at
  // the physical front buttons, which is a logical side/top edge in the rotated
  // orientations — lay out inside the safe area so nothing hides behind them. Vertical
  // positions derive from the safe-area height and font line heights so other panel
  // resolutions scale (review request on #2532).
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  const Layout at = layout();

  UITheme::drawCenteredText(renderer, safe, UI_12_FONT_ID, at.titleY, tr(STR_END_OF_BOOK), true, EpdFontFamily::BOLD);
  if (ratingShown) drawStarRow(renderer, at);
  UITheme::drawCenteredText(renderer, safe, UI_10_FONT_ID, at.subtitleY, tr(STR_EOB_CONTINUE_WITH));

  // The list renders through the FreeInkApp so its rows register touch hit rects. The
  // orientation can have changed since construction (reader menu rotate), so re-derive
  // the device context before laying out.
  uiReady.store(false, std::memory_order_release);
  renderUiApp(app, uiTarget);
  uiReady.store(true, std::memory_order_release);

  const bool onStars = ratingShown && selector.load(std::memory_order_relaxed) < 0;
  const auto labels =
      onStars ? input.mapLabels(input.withBackArrow(tr(STR_BACK)), keepingRating() ? tr(STR_KEEP_RATING) : tr(STR_SAVE),
                                tr(STR_EOB_FEWER_STARS), tr(STR_EOB_MORE_STARS))
              : input.mapLabels(input.withBackArrow(tr(STR_BACK)), tr(STR_OPEN), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}
