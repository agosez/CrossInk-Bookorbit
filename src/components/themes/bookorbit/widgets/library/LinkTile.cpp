#include "LinkTile.h"

#include <GfxRenderer.h>

#include <cstdio>

#include "components/UiAppHelpers.h"
#include "fontIds.h"

namespace BookOrbitHomeLinkTile {
namespace {
using Size = BookOrbitHomeSize;
using BookOrbitHomeLayout::kIconSize;
using BookOrbitHomeLayout::kPad;
}  // namespace

void drawLinkBody(const BookOrbitHomePageContext& context, const Rect& area, const char* title,
                  const freeink::Icon& icon, const int32_t value, const char* unit, const char* detail,
                  const int valueTop) {
  const BookOrbitHomeTiles& tiles = context.tiles;
  tiles.drawFitted(UI_10_FONT_ID, area.x + kPad, area.y + 7, title, area.width - 3 * kPad - kIconSize, true);
  drawLucideIcon(context.renderer, icon, area.x + area.width - kPad - kIconSize, area.y + 7);
  if (value >= 0) {
    char number[12];
    snprintf(number, sizeof(number), "%ld", static_cast<long>(value));
    tiles.drawBigValue(area, number, unit, valueTop);
  }
  if (detail != nullptr) tiles.drawTileFooter(area, detail);
}

void drawLink(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at, const char* title,
              const freeink::Icon& icon, const int32_t value, const char* unit, const char* detail) {
  const Rect& tile = at.rect;
  if (at.size() == Size::S1x1) {
    char number[12] = "-";
    if (value >= 0) snprintf(number, sizeof(number), "%ld", static_cast<long>(value));
    return context.tiles.drawCell(tile, &icon, number, nullptr, title);
  }
  context.tiles.drawTileFrame(tile);
  const int valueTop = at.rows >= 2 ? tile.height / 2 - 34 : BookOrbitHomeTiles::kBigValueTop;
  drawLinkBody(context, tile, title, icon, value, unit, detail, valueTop);
}

}  // namespace BookOrbitHomeLinkTile
