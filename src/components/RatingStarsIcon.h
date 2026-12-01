#pragma once

#include <FreeInkUICore.h>

#include <cstdint>

// A book's rating as a row of five stars for a list row's value slot (ListItem::valueIcon)
// and the Library grid's covers: outlined stars, filled from the left up to the rating, a
// quarter star at a time (3.5 stars: three full stars and half of the fourth). A book
// with no rating shows five empty stars. The UI fonts have no star glyph, so the stars are
// drawn once into small 1-bit bitmaps (~3.7 KB of static RAM, built only with
// CROSSINK_APP_BOOK_RATINGS).
namespace RatingStarsIcon {

// The bitmap for a rating in quarter stars (0, no rating, to 20), or nullptr above 20 or in
// a build without ratings. Valid for the life of the program.
const freeink::ui::BitmapRef* forQuarters(uint8_t quarters);

}  // namespace RatingStarsIcon
