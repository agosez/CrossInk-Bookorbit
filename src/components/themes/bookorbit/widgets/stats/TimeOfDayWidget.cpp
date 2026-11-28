// When in the day reading happens: morning, afternoon, evening and night.
#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>
#include <cstdio>
#include <numeric>

#include "components/icons/afternoon.h"
#include "components/icons/evening.h"
#include "components/icons/morning.h"
#include "components/icons/night.h"
#include "components/themes/bookorbit/BookOrbitHomeModel.h"
#include "components/themes/bookorbit/BookOrbitHomeText.h"
#include "components/themes/bookorbit/widgets/BookOrbitHomeWidget.h"
#include "components/themes/bookorbit/widgets/BookOrbitHomeWidgetRegistry.h"
#include "fontIds.h"

namespace {
using Size = BookOrbitHomeSize;
using BookOrbitHomeLayout::kIconSize;
using BookOrbitHomeLayout::kPad;
using BookOrbitHomeText::formatHours;

// Each moment's bar over its icon. percentAbove writes each moment's share over its bar,
// percentBeside writes it beside the icon instead, and hours adds the hours read under it.
struct MomentsStyle {
  bool percentAbove = false;
  bool percentBeside = false;
  bool hours = false;
};

constexpr StrId kMomentNames[READING_TIME_BUCKET_COUNT] = {StrId::STR_STATS_MORNING, StrId::STR_STATS_AFTERNOON,
                                                           StrId::STR_STATS_EVENING, StrId::STR_STATS_NIGHT};

const uint8_t* momentIcon(const size_t moment) {
  static constexpr const uint8_t* kIcons[READING_TIME_BUCKET_COUNT] = {MorningReaderIcon, AfternoonReaderIcon,
                                                                       EveningReaderIcon, NightReaderIcon};
  return kIcons[moment];
}

void drawMoments(const BookOrbitHomePageContext& context, const Rect& tile, const MomentsStyle& style) {
  GfxRenderer& renderer = context.renderer;
  const BookOrbitHomeTiles& tiles = context.tiles;
  const auto& seconds = context.model.reading.timeOfDaySeconds;
  const uint64_t total = std::accumulate(seconds.begin(), seconds.end(), uint64_t{0});
  const uint32_t highest = std::max<uint32_t>(1, *std::max_element(seconds.begin(), seconds.end()));
  const int columnWidth = (tile.width - 2 * kPad) / static_cast<int>(seconds.size());
  constexpr int kLineHeight = 21;
  const int base = tile.y + tile.height - kIconSize - 8 - (style.hours ? kLineHeight : 0);
  const int chartTop = tile.y + 36 + (style.percentAbove ? kLineHeight : 0);
  const int chartHeight = base - chartTop;
  for (size_t i = 0; i < seconds.size(); i++) {
    const int x = tile.x + kPad + static_cast<int>(i) * columnWidth;
    tiles.drawBar(x + 8, base, columnWidth - 16, chartHeight, seconds[i], highest, seconds[i] == highest);
    char percent[8] = "";
    if (total > 0) snprintf(percent, sizeof(percent), "%d%%", static_cast<int>(seconds[i] * 100ull / total));
    const int percentWidth = renderer.getTextWidth(SMALL_FONT_ID, percent);
    if (style.percentAbove && total > 0) {
      const int barTop = base - std::max(3, static_cast<int>(chartHeight * seconds[i] / highest));
      renderer.drawText(SMALL_FONT_ID, x + (columnWidth - percentWidth) / 2, barTop - kLineHeight, percent);
    }
    int iconX = x + (columnWidth - kIconSize) / 2;
    if (style.percentBeside && total > 0) {
      iconX = x + (columnWidth - kIconSize - 4 - percentWidth) / 2;
      renderer.drawText(SMALL_FONT_ID, iconX + kIconSize + 4, base + 6, percent);
    }
    renderer.drawIcon(momentIcon(i), iconX, base + 4, kIconSize, kIconSize);
    if (style.hours) {
      char hours[16];
      formatHours(seconds[i] / 3600u, hours, sizeof(hours));
      const int hoursWidth = renderer.getTextWidth(SMALL_FONT_ID, hours);
      renderer.drawText(SMALL_FONT_ID, x + (columnWidth - hoursWidth) / 2, base + 4 + kIconSize + 2, hours);
    }
  }
  renderer.drawLine(tile.x + kPad, base, tile.x + tile.width - kPad - 1, base);
}

class TimeOfDayWidget final : public BookOrbitHomeWidget {
 public:
  void draw(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at) const override;
};

void TimeOfDayWidget::draw(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at) const {
  const Rect& tile = at.rect;
  const BookOrbitHomeTiles& tiles = context.tiles;
  MomentsStyle style;
  switch (at.size()) {
    case Size::S1x1: {
      const auto& seconds = context.model.reading.timeOfDaySeconds;
      const uint64_t total = std::accumulate(seconds.begin(), seconds.end(), uint64_t{0});
      const auto favourite = static_cast<size_t>(std::max_element(seconds.begin(), seconds.end()) - seconds.begin());
      char share[8] = "-";
      if (total > 0) snprintf(share, sizeof(share), "%d%%", static_cast<int>(seconds[favourite] * 100ull / total));
      tiles.drawCell(tile, nullptr, share, nullptr,
                     total > 0 ? I18n::getInstance().get(kMomentNames[favourite]) : tr(STR_HOME_TIME_OF_DAY));
      if (total > 0)
        context.renderer.drawIcon(momentIcon(favourite), tile.x + kPad - 2, tile.y + 8, kIconSize, kIconSize);
      return;
    }
    case Size::S2x1:
      break;
    case Size::S4x1:
      style.percentBeside = true;
      break;
    case Size::S2x2:
      style.percentAbove = true;
      break;
    case Size::S4x2:
      style.percentAbove = true;
      style.hours = true;
      break;
  }
  tiles.drawTileHeader(tile, tr(STR_HOME_TIME_OF_DAY));
  drawMoments(context, tile, style);
}

}  // namespace

const BookOrbitHomeWidget& BookOrbitHomeWidgets::timeOfDay() {
  static constexpr TimeOfDayWidget kWidget;
  return kWidget;
}
