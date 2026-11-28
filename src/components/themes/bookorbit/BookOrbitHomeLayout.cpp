#include "BookOrbitHomeLayout.h"

#include <GfxRenderer.h>

#include <algorithm>

#include "components/UITheme.h"

namespace BookOrbitHomeLayout {
namespace {
constexpr int kContentTop = 70;
constexpr int kContentBottomInset = 48;  // the button hints or the touch footer, and a gap
constexpr int kBookRowsPadding = 6;
// The current book and the books being read take two rows wherever a page puts them.
constexpr int kBookTileRows = 2;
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

int bookRowHeight(const int tileHeight) {
  return (tileHeight - kBookRowHeaderHeight - kBookRowsPadding) / (kMaxBooks - 1);
}

BookOrbitHomeStore::CoverSizes coverSizes(const GfxRenderer& renderer) {
  const Grid layout = grid(renderer);
  const int count = BookOrbitHomeShelf::BOOK_COUNT;

  // Under a shelf's captions, room for the selection ring and 4 px of white above the
  // tile's border. Only the X3's short screen lets the height limit the covers; the
  // other boards keep their size, and so their cached covers.
  constexpr int kShelfBottomReserve = kRingOutset + 4;

  BookOrbitHomeStore::CoverSizes sizes;
  sizes.shelfWidth =
      std::min((spanHeight(layout, 2) - kShelfCoverTop - kShelfCaptionHeight - kShelfBottomReserve) * 2 / 3,
               (layout.contentWidth - 2 * kPad - (count - 1) * kGap) / count);
  sizes.shelfHeight = sizes.shelfWidth * 3 / 2;
  sizes.rowHeight = bookRowHeight(spanHeight(layout, kBookTileRows)) - kBookRowCoverInset;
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

Rect bookRowRect(const Rect& tile, const int rowIndex) {
  const int rowHeight = bookRowHeight(tile.height);
  return Rect{tile.x + 5, tile.y + kBookRowHeaderHeight + rowIndex * rowHeight, tile.width - 10, rowHeight};
}

Rect heroCoverRect(const Rect& tile) {
  const int height = tile.height - 2 * kBookPad;
  return Rect{tile.x + kBookPad, tile.y + kBookPad, height * 2 / 3, height};
}

Rect rowCoverRect(const Rect& row) {
  const int height = row.height - kBookRowCoverInset;
  return Rect{row.x + 7, row.y + 5, height * 2 / 3, height};
}

// The covers on a shelf, and the room under them for a caption. The ring needs the
// title's last pixels to end above it, and the neighbouring cover to start clear of it.
Rect shelfCoverRect(const GfxRenderer& renderer, const Rect& tile, const int index) {
  const auto sizes = coverSizes(renderer);
  const int count = BookOrbitHomeShelf::BOOK_COUNT;
  const int gap = (tile.width - 2 * kPad - count * sizes.shelfWidth) / (count - 1);
  return Rect{tile.x + kPad + index * (sizes.shelfWidth + gap), tile.y + kShelfCoverTop, sizes.shelfWidth,
              sizes.shelfHeight + kShelfCaptionHeight};
}

Rect coverSlot(const Grid& grid, const int bookIndex) {
  const Rect tile = cell(grid, 0, 0, kColumns, kBookTileRows);
  if (bookIndex == 0) return heroCoverRect(tile);
  return rowCoverRect(bookRowRect(tile, bookIndex - 1));
}

}  // namespace BookOrbitHomeLayout
