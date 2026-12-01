#include "RatingStarsIcon.h"

#include "AppCapabilities.h"

#if CROSSINK_APP_BOOK_RATINGS

#include <algorithm>
#include <cstring>

namespace {

constexpr int STAR_SIZE = 16;  // each star's square, in pixels
constexpr int STAR_GAP = 2;
constexpr int STRIP_STARS = 5;
constexpr int QUARTERS_PER_STAR = 4;
constexpr int STRIP_QUARTERS = STRIP_STARS * QUARTERS_PER_STAR;
constexpr int STRIP_WIDTH = STRIP_STARS * STAR_SIZE + (STRIP_STARS - 1) * STAR_GAP;
constexpr int STRIP_ROW_BYTES = (STRIP_WIDTH + 7) / 8;

// The end-of-book screen's star: ten corners around its centre, outer and inner in turn from
// the top, in thousandths of the outer radius.
constexpr int STAR_POINTS = 10;
constexpr int16_t STAR_X[STAR_POINTS] = {0, 225, 951, 363, 588, 0, -588, -363, -951, -225};
constexpr int16_t STAR_Y[STAR_POINTS] = {-1000, -309, -309, 118, 809, 382, 809, 118, -309, -309};

// One star's pixels, filled where at least 6 of 16 samples fall inside the outline: crisp on
// the 1-bit panel without losing the thin points. The outline is the filled pixels that touch
// the outside.
uint8_t starMask[STAR_SIZE][STAR_SIZE];
uint8_t starEdge[STAR_SIZE][STAR_SIZE];
// One strip per rating, 0 to 5 stars in quarters: 21 x 176 bytes. Static rather than heap:
// list rows keep these pointers while they draw, so they must never move or fail.
uint8_t pixels[STRIP_QUARTERS + 1][STAR_SIZE * STRIP_ROW_BYTES];
freeink::ui::BitmapRef bitmaps[STRIP_QUARTERS + 1];
bool built = false;

bool insideStar(const float x, const float y, const float* xs, const float* ys) {
  bool inside = false;
  for (int i = 0, j = STAR_POINTS - 1; i < STAR_POINTS; j = i++) {
    if ((ys[i] > y) != (ys[j] > y) && x < (xs[j] - xs[i]) * (y - ys[i]) / (ys[j] - ys[i]) + xs[i]) inside = !inside;
  }
  return inside;
}

bool masked(const int x, const int y) {
  return x >= 0 && y >= 0 && x < STAR_SIZE && y < STAR_SIZE && starMask[y][x] != 0;
}

void buildStar() {
  // The star spans 1.902 radii across and 1.809 down: fit the width, centre the height.
  const float radius = STAR_SIZE / 1.902f;
  const float centreX = STAR_SIZE / 2.0f;
  const float centreY = radius + (STAR_SIZE - 1.809f * radius) / 2.0f;
  float xs[STAR_POINTS];
  float ys[STAR_POINTS];
  for (int i = 0; i < STAR_POINTS; ++i) {
    xs[i] = centreX + STAR_X[i] * radius / 1000.0f;
    ys[i] = centreY + STAR_Y[i] * radius / 1000.0f;
  }
  for (int y = 0; y < STAR_SIZE; ++y) {
    for (int x = 0; x < STAR_SIZE; ++x) {
      int hits = 0;
      for (int sample = 0; sample < 16; ++sample) {
        hits += insideStar(x + (sample % 4 + 0.5f) / 4.0f, y + (sample / 4 + 0.5f) / 4.0f, xs, ys) ? 1 : 0;
      }
      starMask[y][x] = hits >= 6 ? 1 : 0;
    }
  }
  for (int y = 0; y < STAR_SIZE; ++y) {
    for (int x = 0; x < STAR_SIZE; ++x) {
      starEdge[y][x] =
          masked(x, y) && !(masked(x - 1, y) && masked(x + 1, y) && masked(x, y - 1) && masked(x, y + 1)) ? 1 : 0;
    }
  }
}

void build() {
  buildStar();
  for (int quarters = 0; quarters <= STRIP_QUARTERS; ++quarters) {
    uint8_t* data = pixels[quarters];
    memset(data, 0, sizeof(pixels[0]));
    for (int star = 0; star < STRIP_STARS; ++star) {
      // How much of this star is filled, in quarters (0 to 4), from its left edge.
      const int filled = std::max(0, std::min(QUARTERS_PER_STAR, quarters - star * QUARTERS_PER_STAR));
      const int fillRight = filled * STAR_SIZE / QUARTERS_PER_STAR;  // pixels left of this are filled
      const int left = star * (STAR_SIZE + STAR_GAP);
      for (int y = 0; y < STAR_SIZE; ++y) {
        for (int x = 0; x < STAR_SIZE; ++x) {
          if (!starEdge[y][x] && !(starMask[y][x] && x < fillRight)) continue;
          const int px = left + x;
          data[y * STRIP_ROW_BYTES + px / 8] |= static_cast<uint8_t>(0x80 >> (px % 8));  // BW1: a set bit is ink
        }
      }
    }
    freeink::ui::BitmapRef& bitmap = bitmaps[quarters];
    bitmap.data = data;
    bitmap.width = static_cast<uint16_t>(STRIP_WIDTH);
    bitmap.height = STAR_SIZE;
    bitmap.format = freeink::ui::BitmapFormat::BW1;
    bitmap.progmem = false;
  }
  built = true;
}

}  // namespace

const freeink::ui::BitmapRef* RatingStarsIcon::forQuarters(const uint8_t quarters) {
  if (quarters > STRIP_QUARTERS) return nullptr;
  // Lists build their rows on the render task only, so the one-time build never races.
  if (!built) build();
  return &bitmaps[quarters];
}

#else

const freeink::ui::BitmapRef* RatingStarsIcon::forQuarters(uint8_t) { return nullptr; }

#endif
