#include "BookOrbitHomeTiles.h"

#include <Bitmap.h>
#include <Epub.h>
#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <HalStorage.h>

#include <algorithm>
#include <cstdio>

#include "BookOrbitHomeLayout.h"
#include "BookOrbitHomeText.h"
#include "RecentBooksStore.h"
#include "components/UITheme.h"
#include "components/UiAppHelpers.h"
#include "components/icons/listIcons.h"
#include "fontIds.h"

namespace {
using BookOrbitHomeLayout::kIconSize;
using BookOrbitHomeLayout::kMargin;
using BookOrbitHomeLayout::kPad;
using BookOrbitHomeLayout::kTileRadius;
using BookOrbitHomeLayout::kTitleRowTop;

// The big numbers. Boards with scalable reader fonts do not carry the built-in Lexend.
#if CROSSINK_SCALABLE_FONTS
constexpr int kBigFontId = UI_12_FONT_ID;
#else
constexpr int kBigFontId = LEXENDDECA_16_FONT_ID;
#endif
constexpr int kBigValueBaseline = 34;  // from the value's top

// How far in from either end a pill's row starts: the first pixel whose centre falls in the
// end's half circle, counted in half pixels so that odd and even heights both stay exact.
// Two quarter arcs of radius height / 2 share an odd pill's middle row, which then sticks
// out alone as a point.
int pillInset(const int height, const int row) {
  const int dy = 2 * row + 1 - height;
  int inset = 0;
  for (; inset < height / 2; inset++) {
    const int dx = height - 2 * inset - 1;
    if (dx * dx + dy * dy <= height * height) break;
  }
  return inset;
}

void fillPill(const GfxRenderer& renderer, const int x, const int y, const int width, const int height,
              const bool state) {
  for (int row = 0; row < height; row++) {
    const int inset = std::min(pillInset(height, row), width / 2);
    renderer.fillRect(x + inset, y + row, width - 2 * inset, 1, state);
  }
}

// A one-pixel outline: each row of the pill, less the pill one pixel inside it.
void drawPill(const GfxRenderer& renderer, const int x, const int y, const int width, const int height,
              const bool state) {
  for (int row = 0; row < height; row++) {
    const int outer = std::min(pillInset(height, row), width / 2);
    if (row == 0 || row == height - 1) {
      renderer.fillRect(x + outer, y + row, width - 2 * outer, 1, state);
      continue;
    }
    const int inner = 1 + std::min(pillInset(height - 2, row - 1), (width - 2) / 2);
    const int edge = std::max(1, inner - outer);
    renderer.fillRect(x + outer, y + row, edge, 1, state);
    renderer.fillRect(x + width - outer - edge, y + row, edge, 1, state);
  }
}
}  // namespace

std::string BookOrbitHomeTiles::coverPath(const RecentBook& book, const int width, const int height) {
  if (book.coverBmpPath.empty()) return {};
  if (FsHelpers::hasEpubExtension(book.path)) {
    return Epub(book.path, "/.crosspoint").getAdaptiveThumbBmpPath(width, height);
  }
  return UITheme::getCoverThumbPath(book.coverBmpPath, width, height);
}

void BookOrbitHomeTiles::drawTitleRow(const char* title, const int pageCount, const int currentPage) const {
  const int y = kTitleRowTop + UITheme::getTopStatusBarInset(renderer);
  const int titleWidth = renderer.getScreenWidth() - 2 * kMargin - (pageCount * 15 + 8);
  drawFitted(UI_12_FONT_ID, kMargin, y, title, titleWidth, true);
  constexpr int dotRadius = 4;
  int centerX = renderer.getScreenWidth() - kMargin - dotRadius;
  const int centerY = y + 17;
  for (int i = pageCount - 1; i >= 0; i--) {
    drawDot(centerX - dotRadius, centerY - dotRadius, dotRadius, i == currentPage);
    centerX -= 15;
  }
}

void BookOrbitHomeTiles::drawTitleRow(const char* title, const char* counter) const {
  const int y = kTitleRowTop + UITheme::getTopStatusBarInset(renderer);
  const int right = renderer.getScreenWidth() - kMargin;
  const int counterWidth = renderer.getTextWidth(UI_12_FONT_ID, counter);
  drawFitted(UI_12_FONT_ID, kMargin, y, title, right - counterWidth - 12 - kMargin, true);
  drawRightAligned(UI_12_FONT_ID, right, y, counter, false);
}

void BookOrbitHomeTiles::drawFitted(const int fontId, const int x, const int y, const char* text, const int maxWidth,
                                    const bool bold, const bool black) const {
  const auto style = bold ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR;
  renderer.drawText(fontId, x, y, renderer.truncatedText(fontId, text, maxWidth, style).c_str(), black, style);
}

void BookOrbitHomeTiles::drawRightAligned(const int fontId, const int right, const int y, const char* text,
                                          const bool bold) const {
  const auto style = bold ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR;
  renderer.drawText(fontId, right - renderer.getTextWidth(fontId, text, style), y, text, true, style);
}

void BookOrbitHomeTiles::drawTileFrame(const Rect& tile) const {
  renderer.drawRoundedRect(tile.x, tile.y, tile.width, tile.height, 1, kTileRadius, true);
}

void BookOrbitHomeTiles::drawTileHeader(const Rect& tile, const char* title, const freeink::Icon* icon) const {
  drawTileFrame(tile);
  const int reserved = icon != nullptr ? kIconSize + 2 * kPad : kPad;
  drawFitted(UI_10_FONT_ID, tile.x + kPad, tile.y + 7, title, tile.width - kPad - reserved, true);
  if (icon != nullptr) {
    drawLucideIcon(renderer, *icon, tile.x + tile.width - kPad - kIconSize, tile.y + 7);
  }
}

void BookOrbitHomeTiles::drawTileFooter(const Rect& tile, const char* text) const {
  drawFitted(SMALL_FONT_ID, tile.x + kPad, tile.y + tile.height - 26, text, tile.width - 2 * kPad);
}

void BookOrbitHomeTiles::drawDot(const int left, const int top, const int radius, const bool filled) const {
  const int size = 2 * radius + 1;
  if (filled) {
    renderer.fillRoundedRect(left, top, size, size, radius, Color::Black);
  } else {
    renderer.drawRoundedRect(left, top, size, size, 1, radius, true);
  }
}

void BookOrbitHomeTiles::drawBigValue(const Rect& tile, const char* value, const char* unit, const int top) const {
  const int y = tile.y + top;
  const int fontId = renderer.getTextWidth(kBigFontId, value, EpdFontFamily::BOLD) <= tile.width - 2 * kPad
                         ? kBigFontId
                         : UI_12_FONT_ID;
  const int valueY = y + kBigValueBaseline - renderer.getFontAscenderSize(fontId);
  renderer.drawText(fontId, tile.x + kPad, valueY, value, true, EpdFontFamily::BOLD);
  if (unit == nullptr) return;
  // A unit cut short reads worse than none: the caption under a cell says what it counts.
  const int x = tile.x + kPad + renderer.getTextWidth(fontId, value, EpdFontFamily::BOLD) + 5;
  if (renderer.getTextWidth(UI_10_FONT_ID, unit) > tile.x + tile.width - kPad - x) return;
  renderer.drawText(UI_10_FONT_ID, x, y + 14, unit);
}

void BookOrbitHomeTiles::drawCell(const Rect& tile, const freeink::Icon* icon, const char* value, const char* unit,
                                  const char* caption) const {
  drawTileFrame(tile);
  if (icon != nullptr) drawLucideIcon(renderer, *icon, tile.x + kPad - 2, tile.y + 8);
  if (value != nullptr) drawBigValue(tile, value, unit, kCellValueTop);
  if (caption != nullptr) drawTileFooter(tile, caption);
}

void BookOrbitHomeTiles::drawBar(const int x, const int base, const int width, const int chartHeight,
                                 const uint32_t value, const uint32_t highest, const bool emphasized) const {
  const int height = std::max(value > 0 ? 3 : 1, static_cast<int>(chartHeight * value / highest));
  if (emphasized) {
    renderer.fillRect(x, base - height, width, height);
  } else {
    renderer.fillRectDither(x, base - height, width, height, Color::DarkGray);
    renderer.drawRect(x, base - height, width, height);
  }
}

void BookOrbitHomeTiles::drawProgressBar(const int x, const int y, const int width, const int height,
                                         const float fraction, const bool black) const {
  drawPill(renderer, x, y, width, height, black);
  const float clamped = std::clamp(fraction, 0.0f, 1.0f);
  if (clamped <= 0.0f) return;
  const int fill = std::max(height, static_cast<int>(static_cast<float>(width - 2) * clamped + 0.5f));
  fillPill(renderer, x + 1, y + 1, std::min(fill, width - 2), height - 2, black);
}

void BookOrbitHomeTiles::drawColumnChart(const Rect& area, const uint32_t* values, const int count,
                                         const int emphasized, const char* initials, const int maxBarWidth,
                                         const bool labelValues) const {
  const int barWidth = std::min(maxBarWidth, (area.width - (count - 1) * 6) / count);
  const int gap = count > 1 ? (area.width - count * barWidth) / (count - 1) : 0;
  const int labelHeight = initials != nullptr ? 21 : 0;
  const int valueHeight = labelValues ? 21 : 0;
  const int base = area.y + area.height - labelHeight;
  const int chartHeight = base - area.y - valueHeight;
  uint32_t highest = 1;
  for (int i = 0; i < count; i++) highest = std::max(highest, values[i]);
  for (int i = 0; i < count; i++) {
    const int x = area.x + i * (barWidth + gap);
    drawBar(x, base, barWidth, chartHeight, values[i], highest, i == emphasized);
    if (labelValues && values[i] > 0) {
      char value[12];
      snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(values[i]));
      const int top = base - std::max(3, static_cast<int>(chartHeight * values[i] / highest)) - valueHeight;
      renderer.drawText(SMALL_FONT_ID, x + (barWidth - renderer.getTextWidth(SMALL_FONT_ID, value)) / 2, top, value);
    }
    if (initials == nullptr) continue;
    char initial[5];
    BookOrbitHomeText::copyInitial(initials, i, initial, sizeof(initial));
    renderer.drawText(SMALL_FONT_ID, x + (barWidth - renderer.getTextWidth(SMALL_FONT_ID, initial)) / 2, base, initial);
  }
  renderer.drawLine(area.x, base, area.x + area.width - 1, base);
}

void BookOrbitHomeTiles::drawMetrics(const Rect& tile, const char* const* values, const char* const* labels,
                                     const int count) const {
  drawTileFrame(tile);
  drawMetricColumns(tile, tile.y + (tile.height - 50) / 2, tile.y + 24, tile.y + tile.height - 24, values, labels,
                    count);
}

// Values over their labels, in columns split by rules running from ruleTop to ruleBottom.
void BookOrbitHomeTiles::drawMetricColumns(const Rect& tile, const int valueY, const int ruleTop, const int ruleBottom,
                                           const char* const* values, const char* const* labels,
                                           const int count) const {
  const int columnWidth = (tile.width - 2 * kPad) / count;
  for (int i = 0; i < count; i++) {
    const int x = tile.x + kPad + i * columnWidth;
    if (i > 0) renderer.drawLine(x - 9, ruleTop, x - 9, ruleBottom);
    renderer.drawText(UI_12_FONT_ID, x, valueY, values[i], true, EpdFontFamily::BOLD);
    drawFitted(SMALL_FONT_ID, x, valueY + 30, labels[i], columnWidth - 12);
  }
}

void BookOrbitHomeTiles::drawCover(const RecentBook& book, const Rect& slot, const bool onBlack) const {
  drawCoverFile(coverPath(book, slot.width, slot.height).c_str(), slot, onBlack);
}

void BookOrbitHomeTiles::drawCoverFile(const char* path, const Rect& slot, const bool onBlack) const {
  if (path[0] != '\0' && Storage.exists(path)) {
    HalFile file;
    if (Storage.openFileForRead("HOME", path, file)) {
      Bitmap bitmap(file);
      if (bitmap.parseHeaders() == BmpReaderError::Ok) {
        const Rect fitted = fittedBitmapRect(bitmap, slot);
        renderer.fillRect(fitted.x, fitted.y, fitted.width, fitted.height, false);
        renderer.drawBitmap(bitmap, fitted.x, fitted.y, fitted.width, fitted.height);
        renderer.drawRect(fitted.x, fitted.y, fitted.width, fitted.height, !onBlack);
        file.close();
        return;
      }
      file.close();
    }
  }
  renderer.fillRect(slot.x, slot.y, slot.width, slot.height, false);
  renderer.drawRect(slot.x, slot.y, slot.width, slot.height, !onBlack);
  if (slot.width >= icon_book_open_32.w + 8) {
    drawLucideIcon(renderer, icon_book_open_32, slot.x + (slot.width - icon_book_open_32.w) / 2,
                   slot.y + (slot.height - icon_book_open_32.h) / 2);
  }
}
