// The year's heatmap: a cell per day, darker for more reading.
#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <utility>

#include "components/themes/bookorbit/BookOrbitHomeModel.h"
#include "components/themes/bookorbit/BookOrbitHomeText.h"
#include "components/themes/bookorbit/widgets/BookOrbitHomeWidget.h"
#include "components/themes/bookorbit/widgets/BookOrbitHomeWidgetRegistry.h"
#include "fontIds.h"

namespace {
using Action = BookOrbitHomeStops::Action;
using Size = BookOrbitHomeSize;
using BookOrbitHomeLayout::kPad;
using BookOrbitHomeLayout::kRingOutset;
using BookOrbitHomeLayout::kTileRadius;
using BookOrbitHomeText::copyInitial;
using BookOrbitHomeText::copyToken;
using BookOrbitHomeText::formatHours;
constexpr int YEAR_WEEKS = BookOrbitHomeReadingData::YEAR_WEEKS;

// The height the full heatmap, its months and its figures need; a taller tile shares the
// rest between the gap under the header and the one above the figures.
constexpr int kYearContentHeight = 172;

// The heatmap's last weeks as columns of days, Monday on top.
struct Heatmap {
  int x = 0;  // the first column's left edge
  int y = 0;  // Monday's top edge
  int weeks = YEAR_WEEKS;
  int pitch = 8;
  int cellSize = 7;
  // Month names go monthsY over the grid, left of nothing before monthsMinX; none when
  // monthsY is 0.
  int monthsY = 0;
  int monthsMinX = 0;
};

void drawHeatmap(const BookOrbitHomePageContext& context, const Heatmap& map) {
  GfxRenderer& renderer = context.renderer;
  const BookOrbitHomeReadingData& reading = context.model.reading;
  const int firstWeek = YEAR_WEEKS - map.weeks;

  // Month names every other month: every month would run into its neighbour.
  const char* months = tr(STR_HOME_MONTHS_SHORT);
  int previousMonth = 0;
  int monthsSeen = 0;
  for (int week = firstWeek; map.monthsY != 0 && week < YEAR_WEEKS && reading.yearCellCount > 0; week++) {
    ReadingStatsDate monday;
    if (!readingStatsDateFromDayIndex(reading.yearFirstDay + static_cast<uint32_t>(week) * 7u, monday)) continue;
    if (monday.month == previousMonth) continue;
    previousMonth = monday.month;
    if (week == firstWeek && monday.day > 7) continue;
    if (monthsSeen++ % 2 != 0) continue;
    const int x = map.x + (week - firstWeek) * map.pitch;
    if (x < map.monthsMinX) continue;
    // Room for a short month name in any script: Arabic has no abbreviations (12 bytes).
    char token[16];
    copyToken(months, monday.month - 1, token, sizeof(token));
    renderer.drawText(SMALL_FONT_ID, x, map.monthsY, token);
  }

  for (uint16_t cellIndex = static_cast<uint16_t>(firstWeek * 7); cellIndex < reading.yearCellCount; cellIndex++) {
    const int x = map.x + (cellIndex / 7 - firstWeek) * map.pitch;
    const int y = map.y + (cellIndex % 7) * map.pitch;
    switch (reading.yearLevel(cellIndex)) {
      case 0:
        renderer.drawPixel(x + map.cellSize / 2, y + map.cellSize / 2);
        break;
      case 1:
        renderer.fillRectDither(x, y, map.cellSize, map.cellSize, Color::LightGray);
        break;
      case 2:
        renderer.fillRectDither(x, y, map.cellSize, map.cellSize, Color::DarkGray);
        break;
      default:
        renderer.fillRect(x, y, map.cellSize, map.cellSize);
        break;
    }
  }
}

// Monday, Thursday and Sunday's initials beside a heatmap's rows.
void drawHeatmapInitials(const BookOrbitHomePageContext& context, const int x, const Heatmap& map) {
  const char* initials = tr(STR_HOME_WEEKDAY_INITIALS);
  for (const int day : {0, 3, 6}) {
    char initial[5];
    copyInitial(initials, day, initial, sizeof(initial));
    context.renderer.drawText(SMALL_FONT_ID, x, map.y + day * map.pitch + map.cellSize / 2 - 11, initial);
  }
}

// As many whole weeks as fit across width.
int weeksAcross(const int width, const int pitch, const int cellSize) {
  return std::min(YEAR_WEEKS, (width - cellSize) / pitch + 1);
}

// "182 days read", or "182 days" when that is too wide for width.
void formatDaysRead(const GfxRenderer& renderer, const BookOrbitHomeReadingData& reading, const int width, char* out,
                    const size_t outSize) {
  snprintf(out, outSize, "%u %s", static_cast<unsigned>(reading.yearDaysRead), tr(STR_HOME_DAYS_READ));
  if (renderer.getTextWidth(SMALL_FONT_ID, out) <= width) return;
  snprintf(out, outSize, "%u %s", static_cast<unsigned>(reading.yearDaysRead), tr(STR_HOME_DAYS));
}

// Days read, hours over the year and the best month, in count columns.
void drawYearFigures(const BookOrbitHomePageContext& context, const Rect& tile, const int y, const int count) {
  const BookOrbitHomeReadingData& reading = context.model.reading;
  char hours[16];
  formatHours(reading.yearMinutes / 60u, hours, sizeof(hours));
  char best[16];
  formatHours(reading.yearBestMonthMinutes / 60u, best, sizeof(best));
  char daysRead[8];
  snprintf(daysRead, sizeof(daysRead), "%u", static_cast<unsigned>(reading.yearDaysRead));
  const std::array<std::pair<const char*, const char*>, 3> columns{
      {{daysRead, tr(STR_HOME_DAYS_READ)}, {hours, tr(STR_HOME_OVER_A_YEAR)}, {best, tr(STR_HOME_BEST_MONTH)}}};
  const int columnWidth = (tile.width - 2 * kPad) / count;
  for (int i = 0; i < count; i++) {
    const int x = tile.x + kPad + i * columnWidth;
    context.renderer.drawText(UI_12_FONT_ID, x, y, columns[i].first, true, EpdFontFamily::BOLD);
    context.tiles.drawFitted(SMALL_FONT_ID, x, y + 28, columns[i].second, columnWidth - 6);
  }
}

class YearWidget final : public BookOrbitHomeWidget {
 public:
  void draw(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at) const override;
  void addStops(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at,
                BookOrbitHomeStops& stops) const override;
};

void YearWidget::draw(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at) const {
  const Rect& tile = at.rect;
  const BookOrbitHomeTiles& tiles = context.tiles;
  const BookOrbitHomeReadingData& reading = context.model.reading;
  Heatmap map;
  switch (at.size()) {
    case Size::S1x1: {
      tiles.drawTileFrame(tile);
      map.weeks = weeksAcross(tile.width - 2 * kPad, map.pitch, map.cellSize);
      map.x = tile.x + (tile.width - (map.weeks - 1) * map.pitch - map.cellSize) / 2;
      map.y = tile.y + 14;
      drawHeatmap(context, map);
      char daysRead[32];
      formatDaysRead(context.renderer, reading, tile.width - 2 * kPad, daysRead, sizeof(daysRead));
      tiles.drawTileFooter(tile, daysRead);
      return;
    }
    case Size::S2x1:
      tiles.drawTileHeader(tile, tr(STR_HOME_YEAR_IN_READING));
      map.weeks = weeksAcross(tile.width - 2 * kPad, map.pitch, map.cellSize);
      map.x = tile.x + tile.width - kPad - (map.weeks - 1) * map.pitch - map.cellSize;
      map.y = tile.y + 40;
      drawHeatmap(context, map);
      return;
    case Size::S4x1: {
      tiles.drawTileHeader(tile, tr(STR_HOME_YEAR_IN_READING));
      map.pitch = 7;
      map.cellSize = 6;
      map.x = tile.x + tile.width - kPad - (map.weeks - 1) * map.pitch - map.cellSize;
      map.y = tile.y + 44;
      map.monthsY = tile.y + 10;
      map.monthsMinX = tile.x + kPad + 12 +
                       context.renderer.getTextWidth(UI_10_FONT_ID, tr(STR_HOME_YEAR_IN_READING), EpdFontFamily::BOLD);
      drawHeatmap(context, map);
      drawHeatmapInitials(context, map.x - 14, map);
      return;
    }
    case Size::S2x2:
    case Size::S4x2:
      break;
  }

  tiles.drawTileHeader(tile, tr(STR_HOME_YEAR_IN_READING));
  const int spare = std::max(0, tile.height - kYearContentHeight) / 2;
  constexpr int kInitialsWidth = 16;
  map.weeks = weeksAcross(tile.width - 2 * kPad - kInitialsWidth, map.pitch, map.cellSize);
  map.x = tile.x + tile.width - kPad - map.weeks * map.pitch;
  map.y = tile.y + 50 + spare;
  map.monthsY = map.y - 21;
  drawHeatmap(context, map);
  drawHeatmapInitials(context, tile.x + kPad - 2, map);
  // Half the width has room for two figures.
  drawYearFigures(context, tile, map.y + 7 * map.pitch + 6 + spare, at.size() == Size::S4x2 ? 3 : 2);
}

void YearWidget::addStops(const BookOrbitHomePageContext&, const BookOrbitHomeTile& at,
                          BookOrbitHomeStops& stops) const {
  stops.add(at.rect, kTileRadius, kRingOutset, Action::OpenStats);
}

}  // namespace

const BookOrbitHomeWidget& BookOrbitHomeWidgets::year() {
  static constexpr YearWidget kWidget;
  return kWidget;
}
