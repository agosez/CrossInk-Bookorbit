#pragma once

#include "BookOrbitHomePagesStore.h"
#include "BookOrbitHomeStore.h"

class GfxRenderer;
struct Rect;

// The BookOrbit Home's grid of 4 columns by 6 rows and where its tiles and covers sit,
// apart from its drawing: the syncs that fetch covers need the sizes Home draws them at,
// and nothing else of its UI. Which widget goes where is BookOrbitHomePages'.
namespace BookOrbitHomeLayout {

constexpr int kMaxBooks = 4;  // the current book and three rows
constexpr int kMargin = 12;
constexpr int kGap = 8;
constexpr int kPad = 12;
constexpr int kColumns = BookOrbitHomePages::kColumns;
constexpr int kRowCount = BookOrbitHomePages::kRows;
constexpr int kIconSize = 24;  // the icons in tile headers
constexpr int kBookPad = 13;   // inside the current book's tile
constexpr int kBookRowHeaderHeight = 33;
constexpr int kBookRowCoverInset = 10;
constexpr int kShelfCoverTop = 36;
constexpr int kShelfCaptionHeight = 22;
// How far the selection ring is drawn outside what it selects.
constexpr int kRingOutset = 4;
// The tiles' look, shared with the Home menu's tiles (MinimalTheme::drawButtonMenu).
constexpr int kTileRadius = 10;
constexpr int kRingWidth = 3;
constexpr int kTitleRowTop = 27;  // the page title, under the status bar

struct Grid {
  int top = 0;
  int contentWidth = 0;
  int cellWidth = 0;
  int rowHeight = 0;
  int height = 0;
};

Grid grid(const GfxRenderer& renderer);

// How tall a tile spanning this many rows is.
int spanHeight(const Grid& grid, int rows);

// How tall a book row is: three fit under the header of a two-row tile, and a one-row
// tile has room for one, so every size shares the rows' covers.
int bookRowHeight(const Grid& grid);

// The sizes covers are drawn at on this screen.
BookOrbitHomeStore::CoverSizes coverSizes(const GfxRenderer& renderer);

// A rectangle of cells. The last column ends on the content's right edge.
Rect cell(const Grid& grid, int column, int row, int columns = 1, int rows = 1);
Rect slotRect(const Grid& grid, const BookOrbitHomePages::Slot& slot);

// A book row under a tile's header, the rows stacked, or count of them side by side.
Rect bookRowRect(const Grid& grid, const Rect& tile, int rowIndex);
Rect bookColumnRect(const Grid& grid, const Rect& tile, int index, int count);

// Where a cover sits in the current book's tile, and in a book row. A two-by-two tile
// keeps two lines of text under its cover.
Rect heroCoverRect(const Rect& tile);
Rect squareHeroCoverRect(const Rect& tile);
Rect rowCoverRect(const Rect& row);

// One of count covers across a shelf tile, with its caption under it.
Rect shelfCoverRect(const Rect& tile, int index, int count);

// The size a book's cover is drawn at: 0 is the current book, then the rows.
Rect coverSlot(const Grid& grid, int bookIndex);

}  // namespace BookOrbitHomeLayout
