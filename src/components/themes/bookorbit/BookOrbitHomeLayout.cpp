#include "BookOrbitHomeLayout.h"

#include <GfxRenderer.h>

#include <algorithm>

#include "components/UITheme.h"

namespace BookOrbitHomeLayout {
namespace {
constexpr int kContentTop = 70;
constexpr int kContentBottomInset = 48;  // the button hints or the touch footer, and a gap
constexpr int kBookRowsPadding = 6;
// The rows are sized for the two-row tile Home gives the books being read by default.
constexpr int kBookTileRows = 2;
// Under a shelf's captions, room for the selection ring and 4 px of white above the
// tile's border.
constexpr int kShelfBottomReserve = kRingOutset + 4;

int shelfCoverWidth(const Rect& tile, const int count) {
  return std::min((tile.height - kShelfCoverTop - kShelfCaptionHeight - kShelfBottomReserve) * 2 / 3,
                  (tile.width - 2 * kPad - (count - 1) * kGap) / count);
}
}  // namespace

Grid grid(const GfxRenderer& renderer) {
  Grid out;
  out.top = kContentTop + UITheme::getTopStatusBarInset(renderer);
  out.contentWidth = renderer.getScreenWidth() - 2 * kMargin;
  out.cellWidth = (out.contentWidth - (kColumns - 1) * kGap) / kColumns;
  out.height = renderer.getScreenHeight() - kContentBottomInset - out.top;
  out.rowHeight = (out.height - (kRowCount - 1) * kGap) / kRowCount;
  return out;
}

int spanHeight(const Grid& grid, const int rows) { return rows * grid.rowHeight + (rows - 1) * kGap; }

int bookRowHeight(const Grid& grid) {
  return (spanHeight(grid, kBookTileRows) - kBookRowHeaderHeight - kBookRowsPadding) / (kMaxBooks - 1);
}

BookOrbitHomeStore::CoverSizes coverSizes(const GfxRenderer& renderer) {
  const Grid layout = grid(renderer);
  // Only the X3's short screen lets the height limit the shelf's covers; the other
  // boards keep their size, and so their cached covers.
  BookOrbitHomeStore::CoverSizes sizes;
  sizes.shelfWidth = shelfCoverWidth(cell(layout, 0, 0, kColumns, kBookTileRows), BookOrbitHomeShelf::BOOK_COUNT);
  sizes.shelfHeight = sizes.shelfWidth * 3 / 2;
  sizes.rowHeight = bookRowHeight(layout) - kBookRowCoverInset;
  sizes.rowWidth = sizes.rowHeight * 2 / 3;
  return sizes;
}

Rect cell(const Grid& grid, const int column, const int row, const int columns, const int rows) {
  const int x = kMargin + column * (grid.cellWidth + kGap);
  const int y = grid.top + row * (grid.rowHeight + kGap);
  // What the division by four left over goes to the last column.
  const int right =
      column + columns >= kColumns ? kMargin + grid.contentWidth : x + columns * grid.cellWidth + (columns - 1) * kGap;
  return Rect{x, y, right - x, spanHeight(grid, rows)};
}

Rect slotRect(const Grid& grid, const BookOrbitHomePages::Slot& slot) {
  return cell(grid, slot.column, slot.row, slot.columns, slot.rows);
}

Rect bookRowRect(const Grid& grid, const Rect& tile, const int rowIndex) {
  const int rowHeight = bookRowHeight(grid);
  return Rect{tile.x + 5, tile.y + kBookRowHeaderHeight + rowIndex * rowHeight, tile.width - 10, rowHeight};
}

Rect bookColumnRect(const Grid& grid, const Rect& tile, const int index, const int count) {
  const Rect row = bookRowRect(grid, tile, 0);
  const int width = row.width / count;
  return Rect{row.x + index * width, row.y, width, row.height};
}

Rect heroCoverRect(const Rect& tile) {
  const int height = tile.height - 2 * kBookPad;
  return Rect{tile.x + kBookPad, tile.y + kBookPad, height * 2 / 3, height};
}

Rect squareHeroCoverRect(const Rect& tile) {
  constexpr int kTextHeight = 52;  // a title and an author under the cover
  const int height = std::min(tile.height - 2 * kBookPad - kTextHeight, (tile.width - 2 * kBookPad) / 2 * 3 / 2);
  return Rect{tile.x + kBookPad, tile.y + kBookPad, height * 2 / 3, height};
}

Rect rowCoverRect(const Rect& row) {
  const int height = row.height - kBookRowCoverInset;
  return Rect{row.x + 7, row.y + 5, height * 2 / 3, height};
}

// The covers on a shelf, and the room under them for a caption. The ring needs the
// title's last pixels to end above it, and the neighbouring cover to start clear of it.
Rect shelfCoverRect(const Rect& tile, const int index, const int count) {
  const int width = shelfCoverWidth(tile, count);
  const int gap = count > 1 ? (tile.width - 2 * kPad - count * width) / (count - 1) : 0;
  return Rect{tile.x + kPad + index * (width + gap), tile.y + kShelfCoverTop, width,
              width * 3 / 2 + kShelfCaptionHeight};
}

Rect coverSlot(const Grid& grid, const int bookIndex) {
  const Rect tile = cell(grid, 0, 0, kColumns, kBookTileRows);
  if (bookIndex == 0) return heroCoverRect(tile);
  return rowCoverRect(bookRowRect(grid, tile, bookIndex - 1));
}

}  // namespace BookOrbitHomeLayout
