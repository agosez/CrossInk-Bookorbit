#pragma once

#include <cstdint>

#include "components/themes/bookorbit/BookOrbitHomeTiles.h"
#include "components/themes/bookorbit/widgets/BookOrbitHomeWidget.h"

namespace freeink {
struct Icon;
}

// The tiles that open a part of the catalog: a title with its icon, a number and a line
// under it. Catalog, Authors and Series share them.
namespace BookOrbitHomeLinkTile {

// In a tile or part of one, without a frame.
void drawLinkBody(const BookOrbitHomePageContext& context, const Rect& area, const char* title,
                  const freeink::Icon& icon, int32_t value, const char* unit, const char* detail,
                  int valueTop = BookOrbitHomeTiles::kBigValueTop);

// A framed link tile at any size: the number in a corner cell, lower down in a tall tile.
void drawLink(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at, const char* title,
              const freeink::Icon& icon, int32_t value, const char* unit, const char* detail);

}  // namespace BookOrbitHomeLinkTile
