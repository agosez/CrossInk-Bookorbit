#pragma once

#include <cstdint>
#include <string>

class GfxRenderer;
struct RecentBook;
struct Rect;
namespace freeink {
struct Icon;
}

// The drawing the BookOrbit Home's pages share: tile frames and headers, big numbers,
// bars and charts, covers, and the title row over each page.
class BookOrbitHomeTiles {
 public:
  static constexpr int kBigValueTop = 28;
  static constexpr int kCellValueTop = 32;  // under a one-cell tile's icon

  explicit BookOrbitHomeTiles(GfxRenderer& renderer) : renderer(renderer) {}

  // Empty when the book has no cover file to draw.
  static std::string coverPath(const RecentBook& book, int width, int height);

  // The page's title, then a dot per page with the current one filled.
  void drawTitleRow(const char* title, int pageCount, int currentPage) const;
  // The same row with a counter at the right, such as "2 / 11", in place of the dots.
  void drawTitleRow(const char* title, const char* counter) const;

  void drawFitted(int fontId, int x, int y, const char* text, int maxWidth, bool bold = false, bool black = true) const;
  void drawRightAligned(int fontId, int right, int y, const char* text, bool bold = false) const;
  void drawTileFrame(const Rect& tile) const;
  void drawTileHeader(const Rect& tile, const char* title, const freeink::Icon* icon = nullptr) const;
  void drawTileFooter(const Rect& tile, const char* text) const;
  void drawDot(int left, int top, int radius, bool filled) const;
  // A big number at the tile's left, with its unit after it when it fits. top is from the
  // tile's top; a number too wide for the tile drops to the UI font.
  void drawBigValue(const Rect& tile, const char* value, const char* unit, int top = kBigValueTop) const;
  // A one-cell tile: an icon in the corner (or whatever the caller draws there), a big
  // number and what it counts under it.
  void drawCell(const Rect& tile, const freeink::Icon* icon, const char* value, const char* unit,
                const char* caption) const;
  void drawBar(int x, int base, int width, int chartHeight, uint32_t value, uint32_t highest, bool emphasized) const;
  void drawProgressBar(int x, int y, int width, int height, float fraction, bool black = true) const;
  // Bars over their initials, or bare bars when initials is null; labelValues writes each
  // value over its bar.
  void drawColumnChart(const Rect& area, const uint32_t* values, int count, int emphasized, const char* initials,
                       int maxBarWidth = 22, bool labelValues = false) const;
  // A framed tile of values over their labels.
  void drawMetrics(const Rect& tile, const char* const* values, const char* const* labels, int count) const;
  void drawMetricColumns(const Rect& tile, int valueY, int ruleTop, int ruleBottom, const char* const* values,
                         const char* const* labels, int count) const;
  void drawCover(const RecentBook& book, const Rect& slot, bool onBlack) const;
  void drawCoverFile(const char* path, const Rect& slot, bool onBlack) const;

 private:
  GfxRenderer& renderer;
};
