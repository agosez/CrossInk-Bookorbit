// The server's highlight of the day, and the book it comes from.
#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>
#include <cstdio>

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
using BookOrbitHomeLayout::kIconSize;
using BookOrbitHomeLayout::kPad;
using BookOrbitHomeLayout::kRingOutset;
using BookOrbitHomeLayout::kTileRadius;

bool hasHighlight(const BookOrbitHomeModel& model) {
  return model.snapshot && model.snapshot->highlightText[0] != '\0';
}

class HighlightWidget final : public BookOrbitHomeWidget {
 public:
  void draw(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at) const override;
  void addStops(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at,
                BookOrbitHomeStops& stops) const override;
};

void HighlightWidget::draw(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at) const {
  const Rect& tile = at.rect;
  GfxRenderer& renderer = context.renderer;
  const BookOrbitHomeTiles& tiles = context.tiles;
  tiles.drawTileFrame(tile);
  if (!hasHighlight(context.model)) return;
  const BookOrbitHomeSnapshot& snapshot = *context.model.snapshot;
  const Size size = at.size();
  drawLucideIcon(renderer, icon_home_quote_24, tile.x + kPad - 2, tile.y + 6);
  const int textWidth = tile.width - 2 * kPad;
  if (size == Size::S1x1) {
    const int lineHeight = renderer.getLineHeight(SMALL_FONT_ID);
    int y = tile.y + 32;
    const int lines = (tile.y + tile.height - 6 - y) / lineHeight;
    for (const auto& line : renderer.wrappedText(SMALL_FONT_ID, snapshot.highlightText, textWidth, lines)) {
      renderer.drawText(SMALL_FONT_ID, tile.x + kPad, y, line.c_str());
      y += lineHeight;
    }
    return;
  }
  tiles.drawFitted(UI_10_FONT_ID, tile.x + kPad + kIconSize + 4, tile.y + 6, tr(STR_HOME_HIGHLIGHT),
                   textWidth - kIconSize - 4, true);
  // A two-cell tile keeps its room for the text; the others name the book under it.
  const bool hasBook = snapshot.highlightBook[0] != '\0' && size != Size::S2x1;
  // Tight enough for two lines and the book in a one-row tile.
  constexpr int kTextTop = 30;
  const int lines = (tile.height - kTextTop - (hasBook ? 24 : 6)) / renderer.getLineHeight(UI_10_FONT_ID);
  int y = tile.y + kTextTop;
  for (const auto& line : renderer.wrappedText(UI_10_FONT_ID, snapshot.highlightText, textWidth, lines)) {
    renderer.drawText(UI_10_FONT_ID, tile.x + kPad, y, line.c_str());
    y += renderer.getLineHeight(UI_10_FONT_ID);
  }
  if (hasBook) tiles.drawTileFooter(tile, snapshot.highlightBook);
}

void HighlightWidget::addStops(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at,
                               BookOrbitHomeStops& stops) const {
  if (hasHighlight(context.model)) stops.add(at.rect, kTileRadius, kRingOutset, Action::OpenSavedItems);
}

}  // namespace

const BookOrbitHomeWidget& BookOrbitHomeWidgets::highlight() {
  static constexpr HighlightWidget kWidget;
  return kWidget;
}
