// When the current book should be finished at the last two weeks' pace.
#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>
#include <cstdio>

#include "activities/reader/ReadingStatsUtils.h"
#include "components/UiAppHelpers.h"
#include "components/icons/bookOrbitHomeIcons.h"
#include "components/themes/bookorbit/BookOrbitHomeModel.h"
#include "components/themes/bookorbit/BookOrbitHomeText.h"
#include "components/themes/bookorbit/widgets/BookOrbitHomeWidget.h"
#include "components/themes/bookorbit/widgets/BookOrbitHomeWidgetRegistry.h"
#include "fontIds.h"

namespace {
using Action = BookOrbitHomeStops::Action;
using Size = BookOrbitHomeSize;
using BookOrbitHomeLayout::heroCoverRect;
using BookOrbitHomeLayout::kIconSize;
using BookOrbitHomeLayout::kPad;
using BookOrbitHomeLayout::kRingOutset;
using BookOrbitHomeLayout::kTileRadius;
using BookOrbitHomeText::bookTitle;
using BookOrbitHomeText::copyToken;

// When the current book should be finished, as "12 Dec"; false without a forecast.
bool formatFinishDate(const BookOrbitHomeReadingData& reading, char* out, const size_t outSize) {
  if (!reading.hasForecast) return false;
  char month[16];
  copyToken(tr(STR_HOME_MONTHS_SHORT), reading.finishDate.month - 1, month, sizeof(month));
  snprintf(out, outSize, "%u %s", static_cast<unsigned>(reading.finishDate.day), month);
  return true;
}

void formatPace(const BookOrbitHomeReadingData& reading, char* out, const size_t outSize) {
  char duration[16];
  formatCompactReadingDuration(reading.estimatedSecondsLeft, duration, sizeof(duration));
  snprintf(out, outSize, tr(STR_HOME_PACE_FORMAT), duration, static_cast<unsigned>(reading.dailyPaceMinutes));
}

// The current book's bar from x to right, its percentage at the end, centred on centerY.
void drawCurrentProgress(const BookOrbitHomePageContext& context, const int x, const int right, const int centerY) {
  const float progress = context.model.data.currentBookProgress;
  if (!context.model.hasCurrentBook() || progress < 0.0f) return;
  char percent[8];
  snprintf(percent, sizeof(percent), "%d%%", static_cast<int>(progress + 0.5f));
  const int percentWidth = context.renderer.getTextWidth(SMALL_FONT_ID, percent);
  context.tiles.drawProgressBar(x, centerY - 4, right - x - percentWidth - 8, 8, progress / 100.0f);
  context.renderer.drawText(SMALL_FONT_ID, right - percentWidth, centerY - 11, percent);
}

// The cover beside the date, the title, the book's progress, and the pace.
void drawForecastFull(const BookOrbitHomePageContext& context, const Rect& tile) {
  GfxRenderer& renderer = context.renderer;
  const BookOrbitHomeTiles& tiles = context.tiles;
  const BookOrbitHomeModel& model = context.model;
  tiles.drawTileFrame(tile);
  int x = tile.x + kPad;
  if (model.hasCurrentBook()) {
    const Rect slot = heroCoverRect(tile);
    tiles.drawCover(model.data.books->front(), slot, false);
    x = slot.x + slot.width + 14;
  }
  const int right = tile.x + tile.width - kPad;
  renderer.drawText(UI_10_FONT_ID, x, tile.y + 9, tr(STR_HOME_FINISH_BY), true, EpdFontFamily::BOLD);
  drawLucideIcon(renderer, icon_home_calendar_24, right - kIconSize, tile.y + 9);
  char date[24] = "-";
  formatFinishDate(model.reading, date, sizeof(date));
  tiles.drawBigValue(Rect{x - kPad, tile.y, right - x + 2 * kPad, tile.height}, date, nullptr, 34);
  if (!model.hasCurrentBook()) return;
  tiles.drawFitted(UI_10_FONT_ID, x, tile.y + 92, bookTitle(model.data.books->front()), right - x, true);
  drawCurrentProgress(context, x, right, tile.y + 134);
  if (!model.reading.hasForecast) return;
  char pace[48];
  formatPace(model.reading, pace, sizeof(pace));
  tiles.drawFitted(SMALL_FONT_ID, x, tile.y + tile.height - 34, pace, right - x);
}

class ForecastWidget final : public BookOrbitHomeWidget {
 public:
  void draw(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at) const override;
  void addStops(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at,
                BookOrbitHomeStops& stops) const override;
  void addCovers(const BookOrbitHomeLayout::Grid& grid, const BookOrbitHomeTile& at,
                 BookOrbitHomeStore::CoverPlan& covers) const override;
};

void ForecastWidget::draw(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at) const {
  const Rect& tile = at.rect;
  const GfxRenderer& renderer = context.renderer;
  const BookOrbitHomeTiles& tiles = context.tiles;
  const BookOrbitHomeModel& model = context.model;
  const BookOrbitHomeReadingData& reading = model.reading;
  char date[24] = "-";
  formatFinishDate(reading, date, sizeof(date));
  const Size size = at.size();
  switch (size) {
    case Size::S1x1:
      return tiles.drawCell(tile, &icon_home_calendar_24, date, nullptr, tr(STR_HOME_FINISH_BY));
    case Size::S4x2:
      return drawForecastFull(context, tile);
    case Size::S2x1:
    case Size::S4x1:
    case Size::S2x2:
      break;
  }
  tiles.drawTileHeader(tile, tr(STR_HOME_FINISH_BY), &icon_home_calendar_24);
  renderer.drawText(UI_12_FONT_ID, tile.x + kPad, tile.y + 37, date, true, EpdFontFamily::BOLD);
  if (size == Size::S4x1) {
    drawCurrentProgress(context, tile.x + tile.width / 2, tile.x + tile.width - kPad, tile.y + 52);
  } else if (size == Size::S2x2 && model.hasCurrentBook()) {
    tiles.drawFitted(UI_10_FONT_ID, tile.x + kPad, tile.y + 84, bookTitle(model.data.books->front()),
                     tile.width - 2 * kPad, true);
    drawCurrentProgress(context, tile.x + kPad, tile.x + tile.width - kPad, tile.y + 130);
  }
  if (!reading.hasForecast) return;
  char pace[48];
  formatPace(reading, pace, sizeof(pace));
  tiles.drawTileFooter(tile, pace);
}

void ForecastWidget::addStops(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at,
                              BookOrbitHomeStops& stops) const {
  if (context.model.hasCurrentBook()) stops.add(at.rect, kTileRadius, kRingOutset, Action::OpenBook);
}

// Only the full tile has room for the current book's cover, the size of its own tile's.
void ForecastWidget::addCovers(const BookOrbitHomeLayout::Grid&, const BookOrbitHomeTile& at,
                               BookOrbitHomeStore::CoverPlan& covers) const {
  if (at.size() != Size::S4x2) return;
  const Rect cover = heroCoverRect(at.rect);
  covers.add(BookOrbitHomeStore::CoverPlan::List::CurrentBook, 1, cover.width, cover.height);
}

}  // namespace

const BookOrbitHomeWidget& BookOrbitHomeWidgets::forecast() {
  static constexpr ForecastWidget kWidget;
  return kWidget;
}
