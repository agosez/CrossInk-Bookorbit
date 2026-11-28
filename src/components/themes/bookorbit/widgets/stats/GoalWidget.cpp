// The server's yearly goal and the pace toward it, or the books finished here without one.
#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>
#include <cstdio>

#include "activities/reader/GlobalReadingStats.h"
#include "components/icons/bookOrbitHomeIcons.h"
#include "components/themes/bookorbit/BookOrbitHomeModel.h"
#include "components/themes/bookorbit/BookOrbitHomeText.h"
#include "components/themes/bookorbit/widgets/BookOrbitHomeWidget.h"
#include "components/themes/bookorbit/widgets/BookOrbitHomeWidgetRegistry.h"
#include "fontIds.h"

namespace {
using Size = BookOrbitHomeSize;
using BookOrbitHomeLayout::kPad;
using BookOrbitHomeText::formatCount;

// The goal's progress, and where in its year today falls. False outside the goal's year,
// when there is no pace to keep.
bool goalYearFraction(const BookOrbitHomeModel& model, float& fraction, uint32_t& paceBooks) {
  const BookOrbitHomeSnapshot* snapshot = model.snapshot.get();
  if (!model.hasToday || model.today.date.year != snapshot->goalYear) return false;
  ReadingStatsDate newYear;
  newYear.year = model.today.date.year;
  newYear.month = 1;
  newYear.day = 1;
  const uint32_t dayOfYear = readingStatsDayIndex(model.today.date) - readingStatsDayIndex(newYear) + 1;
  const uint32_t daysInYear = isLeapYear(model.today.date.year) ? 366u : 365u;
  fraction = static_cast<float>(dayOfYear) / static_cast<float>(daysInYear);
  paceBooks = static_cast<uint32_t>(std::max<int32_t>(0, model.reading.goalCompleted)) * daysInYear / dayOfYear;
  return true;
}

// A box per book of the goal, filled once read. False when the boxes would be too small
// to tell apart, for the caller to draw a bar instead.
bool drawGoalBoxes(const BookOrbitHomePageContext& context, const Rect& area, const int goal, const int completed) {
  constexpr int kMinPitch = 10;
  constexpr int kMaxPitch = 28;
  int pitch = 0;
  int columns = 1;
  for (int count = 1; count <= goal; count++) {
    const int rows = (goal + count - 1) / count;
    const int candidate = std::min(area.width / count, area.height / rows);
    if (candidate > pitch) {
      pitch = candidate;
      columns = count;
    }
  }
  if (pitch < kMinPitch) return false;
  pitch = std::min(pitch, kMaxPitch);
  const int size = pitch - std::max(3, pitch / 6);
  for (int i = 0; i < goal; i++) {
    const int x = area.x + (i % columns) * pitch;
    const int y = area.y + (i / columns) * pitch;
    if (i < completed) {
      context.renderer.fillRoundedRect(x, y, size, size, 3, Color::Black);
    } else {
      context.renderer.drawRoundedRect(x, y, size, size, 1, 3, true);
    }
  }
  return true;
}

// The goal's bar, with a tick where the year has got to.
void drawGoalBar(const BookOrbitHomePageContext& context, const int x, const int y, const int width,
                 const float progress, const float yearFraction) {
  constexpr int kHeight = 10;
  context.tiles.drawProgressBar(x, y, width, kHeight, progress);
  if (yearFraction <= 0.0f) return;
  const int tickX = x + static_cast<int>(static_cast<float>(width - 1) * std::min(1.0f, yearFraction));
  context.renderer.fillRect(tickX - 1, y - 4, 3, kHeight + 8);
}

class GoalWidget final : public BookOrbitHomeWidget {
 public:
  void draw(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at) const override;
};

void GoalWidget::draw(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at) const {
  const Rect& tile = at.rect;
  const BookOrbitHomeTiles& tiles = context.tiles;
  const BookOrbitHomeModel& model = context.model;
  const BookOrbitHomeSnapshot* snapshot = model.snapshot.get();
  const Size size = at.size();
  if (!snapshot || snapshot->goalBooks <= 0) {
    char value[12];
    formatCount(model.data.stats ? model.data.stats->completedBooks : 0, value, sizeof(value));
    if (size == Size::S1x1) return tiles.drawCell(tile, &icon_home_trophy_24, value, nullptr, tr(STR_HOME_FINISHED));
    tiles.drawTileHeader(tile, tr(STR_HOME_FINISHED), &icon_home_trophy_24);
    tiles.drawBigValue(tile, value, tr(STR_HOME_BOOKS));
    tiles.drawTileFooter(tile, tr(STR_HOME_ON_THIS_DEVICE));
    return;
  }

  const int32_t completed = model.reading.goalCompleted;
  const int goal = snapshot->goalBooks;
  char title[32];
  snprintf(title, sizeof(title), tr(STR_HOME_GOAL_FORMAT), static_cast<unsigned>(snapshot->goalYear));
  if (size == Size::S1x1) {
    char value[24];
    snprintf(value, sizeof(value), "%ld/%d", static_cast<long>(completed), goal);
    return tiles.drawCell(tile, &icon_home_trophy_24, value, nullptr, title);
  }
  tiles.drawTileHeader(tile, title, &icon_home_trophy_24);
  char value[12];
  snprintf(value, sizeof(value), "%ld", static_cast<long>(completed));
  char unit[32];
  snprintf(unit, sizeof(unit), tr(STR_HOME_OF_BOOKS_FORMAT), static_cast<unsigned>(goal));
  tiles.drawBigValue(tile, value, unit);
  float yearFraction = 0.0f;
  uint32_t paceBooks = 0;
  if (goalYearFraction(model, yearFraction, paceBooks)) {
    char pace[32];
    snprintf(pace, sizeof(pace), tr(STR_HOME_ON_PACE_FORMAT), static_cast<unsigned>(paceBooks));
    tiles.drawTileFooter(tile, pace);
  }

  const float progress = static_cast<float>(completed) / static_cast<float>(goal);
  const int innerWidth = tile.width - 2 * kPad;
  switch (size) {
    case Size::S1x1:
    case Size::S2x1:
      return;
    case Size::S4x1:
      drawGoalBar(context, tile.x + tile.width / 2, tile.y + 46, tile.width / 2 - kPad, progress, yearFraction);
      return;
    case Size::S2x2: {
      const Rect boxes{tile.x + kPad, tile.y + 74, innerWidth, tile.height - 74 - 34};
      if (!drawGoalBoxes(context, boxes, goal, completed)) {
        drawGoalBar(context, boxes.x, boxes.y + boxes.height / 2, boxes.width, progress, yearFraction);
      }
      return;
    }
    case Size::S4x2: {
      const Rect boxes{tile.x + kPad, tile.y + 74, innerWidth, tile.height - 74 - 60};
      drawGoalBoxes(context, boxes, goal, completed);
      drawGoalBar(context, tile.x + kPad, tile.y + tile.height - 50, innerWidth, progress, yearFraction);
      return;
    }
  }
}

}  // namespace

const BookOrbitHomeWidget& BookOrbitHomeWidgets::goal() {
  static constexpr GoalWidget kWidget;
  return kWidget;
}
