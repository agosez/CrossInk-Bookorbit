#pragma once

#include <FreeInkUICore.h>

#include <cstdint>

// A book's rating as a row of filled stars (1 to 5) for a list row's value slot
// (ListItem::valueIcon). The UI fonts have no star glyph, so the stars are drawn once into
// small 1-bit bitmaps (~0.9 KB of static RAM, built only with CROSSINK_APP_BOOK_RATINGS).
namespace RatingStarsIcon {

// The bitmap for `stars` filled stars, or nullptr for 0 (no rating) or a build without
// ratings. Valid for the life of the program.
const freeink::ui::BitmapRef* forStars(uint8_t stars);

}  // namespace RatingStarsIcon
