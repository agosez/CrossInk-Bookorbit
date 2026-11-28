// What the card holds: the Library's books, the catalog's downloads, and the space used.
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
using Action = BookOrbitHomeStops::Action;
using Size = BookOrbitHomeSize;
using BookOrbitHomeLayout::kPad;
using BookOrbitHomeLayout::kRingOutset;
using BookOrbitHomeLayout::kTileRadius;

// Decimal gigabytes, as card capacities are sold: one decimal under 10 GB.
void formatGigabytes(const uint64_t bytes, char* out, const size_t outSize) {
  const auto tenths = static_cast<unsigned long>((bytes + 50000000ull) / 100000000ull);
  if (tenths >= 100) {
    snprintf(out, outSize, "%lu", (tenths + 5) / 10);
  } else {
    snprintf(out, outSize, "%lu.%lu", tenths / 10, tenths % 10);
  }
}

class CardWidget final : public BookOrbitHomeWidget {
 public:
  void draw(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at) const override;
  void addStops(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at,
                BookOrbitHomeStops& stops) const override;
};

// The Library's books and the ones the catalog downloaded, over a bar of how full the
// card is: its used and total space beside the bar, or under it in a tall tile.
void CardWidget::draw(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at) const {
  const Rect& tile = at.rect;
  GfxRenderer& renderer = context.renderer;
  const BookOrbitHomeTiles& tiles = context.tiles;
  const BookOrbitHomeModel& model = context.model;
  char books[12] = "-";
  if (model.cardBookCount >= 0) snprintf(books, sizeof(books), "%ld", static_cast<long>(model.cardBookCount));
  const Size size = at.size();
  if (size == Size::S1x1) return tiles.drawCell(tile, &icon_home_card_24, books, nullptr, tr(STR_HOME_ON_CARD));
  tiles.drawTileHeader(tile, tr(STR_HOME_ON_CARD), &icon_home_card_24);
  char server[12];
  snprintf(server, sizeof(server), "%ld", static_cast<long>(model.serverBookCount));
  const char* values[] = {books, server};
  const char* labels[] = {tr(STR_HOME_BOOKS), tr(STR_BOOKORBIT)};
  const bool tall = at.rows >= 2;
  const int valueY = tile.y + (tall ? 44 : 30);
  // Without an account nothing came from the catalog.
  tiles.drawMetricColumns(tile, valueY, valueY, valueY + 44, values, labels, model.hasAccount ? 2 : 1);
  if (model.cardTotalBytes == 0) return;

  char used[8];
  char total[8];
  formatGigabytes(model.cardUsedBytes, used, sizeof(used));
  formatGigabytes(model.cardTotalBytes, total, sizeof(total));
  char space[24];
  snprintf(space, sizeof(space), tr(STR_HOME_STORAGE_FORMAT), used, total);
  const float fraction =
      static_cast<float>(static_cast<double>(model.cardUsedBytes) / static_cast<double>(model.cardTotalBytes));
  const int textWidth = renderer.getTextWidth(SMALL_FONT_ID, space);
  if (tall) {
    constexpr int kBarHeight = 14;
    tiles.drawProgressBar(tile.x + kPad, tile.y + tile.height - 26 - 10 - kBarHeight, tile.width - 2 * kPad, kBarHeight,
                          fraction);
    tiles.drawTileFooter(tile, space);
    char percent[8];
    snprintf(percent, sizeof(percent), "%d%%", static_cast<int>(fraction * 100.0f + 0.5f));
    tiles.drawRightAligned(SMALL_FONT_ID, tile.x + tile.width - kPad, tile.y + tile.height - 26, percent);
    return;
  }
  constexpr int kBarHeight = 10;
  const int barY = tile.y + tile.height - kPad - kBarHeight;
  tiles.drawProgressBar(tile.x + kPad, barY, tile.width - 2 * kPad - textWidth - 8, kBarHeight, fraction);
  renderer.drawText(SMALL_FONT_ID, tile.x + tile.width - kPad - textWidth,
                    barY + (kBarHeight - renderer.getLineHeight(SMALL_FONT_ID)) / 2, space);
}

void CardWidget::addStops(const BookOrbitHomePageContext&, const BookOrbitHomeTile& at,
                          BookOrbitHomeStops& stops) const {
  stops.add(at.rect, kTileRadius, kRingOutset, Action::OpenLibrary);
}

}  // namespace

const BookOrbitHomeWidget& BookOrbitHomeWidgets::card() {
  static constexpr CardWidget kWidget;
  return kWidget;
}
