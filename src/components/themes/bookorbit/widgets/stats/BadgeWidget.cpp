// The server's next badge and how far along it is.
#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>
#include <cstdio>

#include "components/icons/bookOrbitHomeIcons.h"
#include "components/themes/bookorbit/BookOrbitHomeModel.h"
#include "components/themes/bookorbit/BookOrbitHomeText.h"
#include "components/themes/bookorbit/widgets/BookOrbitHomeWidget.h"
#include "components/themes/bookorbit/widgets/BookOrbitHomeWidgetRegistry.h"
#include "fontIds.h"

namespace {
using Size = BookOrbitHomeSize;
using BookOrbitHomeLayout::kPad;

class BadgeWidget final : public BookOrbitHomeWidget {
 public:
  void draw(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at) const override;
};

void BadgeWidget::draw(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at) const {
  const Rect& tile = at.rect;
  GfxRenderer& renderer = context.renderer;
  const BookOrbitHomeTiles& tiles = context.tiles;
  const Size size = at.size();
  const bool hasBadge = context.model.snapshot && context.model.snapshot->badgeThreshold > 0;
  if (!hasBadge) {
    if (size == Size::S1x1) return tiles.drawCell(tile, &icon_home_award_24, "-", nullptr, tr(STR_HOME_NEXT_BADGE));
    return tiles.drawTileHeader(tile, tr(STR_HOME_NEXT_BADGE), &icon_home_award_24);
  }
  const BookOrbitHomeSnapshot& snapshot = *context.model.snapshot;
  const float progress = static_cast<float>(snapshot.badgeProgress) / static_cast<float>(snapshot.badgeThreshold);
  char percent[8];
  snprintf(percent, sizeof(percent), "%d%%", static_cast<int>(std::min(1.0f, progress) * 100.0f));
  if (size == Size::S1x1) return tiles.drawCell(tile, &icon_home_award_24, percent, nullptr, snapshot.badgeName);

  tiles.drawTileHeader(tile, tr(STR_HOME_NEXT_BADGE), &icon_home_award_24);
  char counts[24];
  snprintf(counts, sizeof(counts), tr(STR_HOME_BADGE_PROGRESS_FORMAT), static_cast<unsigned>(snapshot.badgeProgress),
           static_cast<unsigned>(snapshot.badgeThreshold));
  const int innerWidth = tile.width - 2 * kPad;
  switch (size) {
    case Size::S1x1:
    case Size::S2x1: {
      tiles.drawFitted(UI_10_FONT_ID, tile.x + kPad, tile.y + 34, snapshot.badgeName, innerWidth, true);
      // 8 px above the footer, which sits 26 px from the bottom: a one-row tile is all
      // the badge gets, 105 px on the X3.
      constexpr int kBarHeight = 8;
      tiles.drawProgressBar(tile.x + kPad, tile.y + tile.height - 26 - 8 - kBarHeight, innerWidth, kBarHeight,
                            progress);
      tiles.drawTileFooter(tile, counts);
      return;
    }
    case Size::S4x1: {
      tiles.drawFitted(UI_10_FONT_ID, tile.x + kPad, tile.y + 36, snapshot.badgeName, innerWidth, true);
      constexpr int kBarHeight = 10;
      const int barY = tile.y + tile.height - kPad - kBarHeight - 4;
      const int countsWidth = renderer.getTextWidth(SMALL_FONT_ID, counts);
      tiles.drawProgressBar(tile.x + kPad, barY, innerWidth - countsWidth - 10, kBarHeight, progress);
      renderer.drawText(SMALL_FONT_ID, tile.x + tile.width - kPad - countsWidth, barY - 6, counts);
      return;
    }
    case Size::S2x2:
    case Size::S4x2:
      break;
  }
  const int nameFont = size == Size::S4x2 ? UI_12_FONT_ID : UI_10_FONT_ID;
  const int lineHeight = renderer.getLineHeight(nameFont);
  int y = tile.y + 36;
  for (const auto& line : renderer.wrappedText(nameFont, snapshot.badgeName, innerWidth, 2, EpdFontFamily::BOLD)) {
    renderer.drawText(nameFont, tile.x + kPad, y, line.c_str(), true, EpdFontFamily::BOLD);
    y += lineHeight;
  }
  tiles.drawBigValue(tile, percent, nullptr, std::max(y - tile.y + 4, tile.height / 2 - 20));
  const int barHeight = size == Size::S4x2 ? 14 : 10;
  tiles.drawProgressBar(tile.x + kPad, tile.y + tile.height - 26 - 10 - barHeight, innerWidth, barHeight, progress);
  tiles.drawTileFooter(tile, counts);
}

}  // namespace

const BookOrbitHomeWidget& BookOrbitHomeWidgets::badge() {
  static constexpr BadgeWidget kWidget;
  return kWidget;
}
