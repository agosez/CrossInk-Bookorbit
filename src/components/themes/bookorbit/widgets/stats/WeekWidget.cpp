// The minutes read on each of the last seven days.
#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>
#include <cstdio>

#include "activities/reader/ReadingStatsUtils.h"
#include "components/themes/bookorbit/BookOrbitHomeModel.h"
#include "components/themes/bookorbit/BookOrbitHomeText.h"
#include "components/themes/bookorbit/widgets/BookOrbitHomeWidget.h"
#include "components/themes/bookorbit/widgets/BookOrbitHomeWidgetRegistry.h"
#include "fontIds.h"

namespace {
using Size = BookOrbitHomeSize;
using BookOrbitHomeLayout::kPad;

class WeekWidget final : public BookOrbitHomeWidget {
 public:
  void draw(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at) const override;
};

void WeekWidget::draw(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at) const {
  const Rect& tile = at.rect;
  const BookOrbitHomeTiles& tiles = context.tiles;
  const BookOrbitHomeReadingData& reading = context.model.reading;
  char total[16] = "0";
  if (reading.weekTotal > 0) formatCompactReadingDuration(reading.weekTotal * 60u, total, sizeof(total));
  const Size size = at.size();
  if (size == Size::S1x1) {
    tiles.drawCell(tile, nullptr, total, nullptr, tr(STR_HOME_THIS_WEEK));
    tiles.drawColumnChart(Rect{tile.x + kPad, tile.y + 8, tile.width - 2 * kPad, 24}, reading.weekMinutes.data(), 7, 6,
                          nullptr, 8);
    return;
  }
  tiles.drawTileHeader(tile, tr(STR_HOME_THIS_WEEK));
  if (reading.weekTotal > 0) tiles.drawRightAligned(UI_10_FONT_ID, tile.x + tile.width - kPad, tile.y + 7, total, true);

  char initials[32];
  BookOrbitHomeText::copyLastSevenInitials(context.model.dayOfWeek(), initials, sizeof(initials));
  char average[48];
  char perDay[16];
  formatCompactReadingDuration(reading.weekTotal * 60u / 7u, perDay, sizeof(perDay));
  snprintf(average, sizeof(average), "%s %s", tr(STR_STATS_DAILY_AVG_LBL), reading.weekTotal > 0 ? perDay : "-");
  const Rect chart{tile.x + kPad, tile.y + 36, tile.width - 2 * kPad, tile.height - 36 - 4};
  switch (size) {
    case Size::S1x1:
    case Size::S2x1:
      tiles.drawColumnChart(chart, reading.weekMinutes.data(), 7, 6, initials);
      return;
    case Size::S4x1: {
      const int totalWidth = context.renderer.getTextWidth(UI_10_FONT_ID, total, EpdFontFamily::BOLD);
      const int averageRight = tile.x + tile.width - kPad - (reading.weekTotal > 0 ? totalWidth + 16 : 0);
      tiles.drawRightAligned(SMALL_FONT_ID, averageRight, tile.y + 10, average);
      tiles.drawColumnChart(chart, reading.weekMinutes.data(), 7, 6, initials, 40);
      return;
    }
    case Size::S2x2:
    case Size::S4x2:
      tiles.drawColumnChart(Rect{chart.x, chart.y, chart.width, chart.height - 26}, reading.weekMinutes.data(), 7, 6,
                            initials, 40, true);
      tiles.drawTileFooter(tile, average);
      return;
  }
}

}  // namespace

const BookOrbitHomeWidget& BookOrbitHomeWidgets::week() {
  static constexpr WeekWidget kWidget;
  return kWidget;
}
