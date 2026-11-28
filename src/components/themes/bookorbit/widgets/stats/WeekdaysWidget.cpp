// On which days of the week reading happens, in minutes a day over the year.
#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>
#include <array>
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

// Minutes a day for each weekday over the heatmap's window, which starts on a Monday.
void weekdayAverages(const BookOrbitHomeReadingData& reading, std::array<uint32_t, READING_DAY_OF_WEEK_COUNT>& out) {
  for (size_t day = 0; day < out.size(); day++) {
    const uint32_t count =
        reading.yearCellCount / 7u + (day < static_cast<size_t>(reading.yearCellCount % 7u) ? 1u : 0u);
    out[day] = count > 0 ? reading.weekdayMinutes[day] / count : 0;
  }
}

class WeekdaysWidget final : public BookOrbitHomeWidget {
 public:
  void draw(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at) const override;
};

void WeekdaysWidget::draw(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at) const {
  const Rect& tile = at.rect;
  const BookOrbitHomeTiles& tiles = context.tiles;
  const BookOrbitHomeReadingData& reading = context.model.reading;
  std::array<uint32_t, READING_DAY_OF_WEEK_COUNT> averages{};
  weekdayAverages(reading, averages);
  const auto highest = static_cast<int>(std::max_element(averages.begin(), averages.end()) - averages.begin());
  const char* initials = tr(STR_HOME_WEEKDAY_INITIALS);
  const int count = static_cast<int>(averages.size());
  static constexpr StrId kDayNames[READING_DAY_OF_WEEK_COUNT] = {
      StrId::STR_STATS_MON, StrId::STR_STATS_TUE, StrId::STR_STATS_WED, StrId::STR_STATS_THU,
      StrId::STR_STATS_FRI, StrId::STR_STATS_SAT, StrId::STR_STATS_SUN};
  const Size size = at.size();
  if (size == Size::S1x1) {
    char minutes[16] = "-";
    if (averages[static_cast<size_t>(highest)] > 0) {
      formatCompactReadingDuration(averages[static_cast<size_t>(highest)] * 60u, minutes, sizeof(minutes));
    }
    tiles.drawCell(tile, nullptr, minutes, nullptr, I18n::getInstance().get(kDayNames[highest]));
    tiles.drawColumnChart(Rect{tile.x + kPad, tile.y + 8, tile.width - 2 * kPad, 24}, averages.data(), count, highest,
                          nullptr, 8);
    return;
  }
  tiles.drawTileHeader(tile, tr(STR_HOME_WEEKDAYS));
  const Rect chart{tile.x + kPad, tile.y + 36, tile.width - 2 * kPad, tile.height - 36 - 4};
  switch (size) {
    case Size::S1x1:
    case Size::S2x1:
      tiles.drawColumnChart(chart, averages.data(), count, highest, initials);
      return;
    case Size::S2x2:
      tiles.drawColumnChart(chart, averages.data(), count, highest, initials, 22, true);
      return;
    case Size::S4x1:
      tiles.drawColumnChart(chart, averages.data(), count, highest, initials, 40, true);
      return;
    case Size::S4x2: {
      if (averages[static_cast<size_t>(highest)] > 0) {
        tiles.drawRightAligned(UI_10_FONT_ID, tile.x + tile.width - kPad, tile.y + 7,
                               I18n::getInstance().get(kDayNames[highest]), true);
      }
      tiles.drawColumnChart(Rect{chart.x, chart.y, chart.width, chart.height - 26}, averages.data(), count, highest,
                            initials, 40, true);
      char perDay[16] = "-";
      if (reading.yearCellCount > 0 && reading.yearMinutes > 0) {
        formatCompactReadingDuration(reading.yearMinutes * 60u / reading.yearCellCount, perDay, sizeof(perDay));
      }
      char average[48];
      snprintf(average, sizeof(average), "%s %s", tr(STR_STATS_DAILY_AVG_LBL), perDay);
      tiles.drawTileFooter(tile, average);
      return;
    }
  }
}

}  // namespace

const BookOrbitHomeWidget& BookOrbitHomeWidgets::weekdays() {
  static constexpr WeekdaysWidget kWidget;
  return kWidget;
}
