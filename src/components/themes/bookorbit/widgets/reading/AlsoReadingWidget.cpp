// The other books being read: on the card, then what the server says is being read
// elsewhere, with a link to all of them.
#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>
#include <cstdio>

#include "components/UiAppHelpers.h"
#include "components/icons/bookOrbitHomeIcons.h"
#include "components/themes/bookorbit/BookOrbitHomeModel.h"
#include "components/themes/bookorbit/BookOrbitHomeText.h"
#include "components/themes/bookorbit/widgets/BookOrbitHomeWidget.h"
#include "components/themes/bookorbit/widgets/BookOrbitHomeWidgetRegistry.h"
#include "fontIds.h"

namespace {
using Action = BookOrbitHomeStops::Action;
using Size = BookOrbitHomeSize;
using BookOrbitHomeLayout::bookColumnRect;
using BookOrbitHomeLayout::bookRowRect;
using BookOrbitHomeLayout::kBookRowHeaderHeight;
using BookOrbitHomeLayout::kIconSize;
using BookOrbitHomeLayout::kPad;
using BookOrbitHomeLayout::kRingOutset;
using BookOrbitHomeLayout::kTileRadius;
using BookOrbitHomeLayout::rowCoverRect;
using BookOrbitHomeText::bookTitle;
using BookOrbitHomeText::formatPercent;

// The count of what the link opens: the server's books in progress once a sync has
// counted them, the recent books on the card before that or without an account.
void formatAlsoReadingLink(const BookOrbitHomeModel& model, char* out, const size_t outSize) {
  const auto count = model.snapshot && model.snapshot->continueTotal >= 0
                         ? static_cast<unsigned>(model.snapshot->continueTotal)
                         : static_cast<unsigned>(model.data.recentBookCount);
  snprintf(out, outSize, tr(STR_HOME_ALL_FORMAT), count);
}

// Button boards ring the header's link alone, clear of its text so that erasing the ring
// leaves the text whole, and right-aligned with the rows' rings. Touch boards draw no
// ring, so the whole header band takes the tap: an easier target than a line of text.
Rect alsoReadingLinkRect(const BookOrbitHomePageContext& context, const Rect& tile) {
  if (!context.showRing) return Rect{tile.x, tile.y, tile.width, kBookRowHeaderHeight};
  char link[24];
  formatAlsoReadingLink(context.model, link, sizeof(link));
  // The text ends kPad from the tile's edge; the ring keeps 4 px from it on either side,
  // and ends on the header band's last line, just above the first row.
  const int right = tile.x + tile.width - 5;
  const int width = context.renderer.getTextWidth(SMALL_FONT_ID, link) + kPad + 2;
  return Rect{right - width, tile.y + 4, width, kBookRowHeaderHeight - 4};
}

// How many rows a tile this size has room for: three stacked under the header of a
// two-row tile or side by side on a band, one on a narrow single row.
int alsoReadingRowSlots(const Size size) {
  switch (size) {
    case Size::S1x1:
    case Size::S2x1:
      return 1;
    case Size::S2x2:
    case Size::S4x1:
    case Size::S4x2:
      break;
  }
  return BookOrbitHomeLayout::kMaxBooks - 1;
}

int alsoReadingRowCount(const BookOrbitHomeModel& model, const Size size) {
  return std::min(model.rowCount, alsoReadingRowSlots(size));
}

Rect alsoReadingRowRect(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at, const int index) {
  if (at.size() == Size::S4x1) {
    return bookColumnRect(context.grid, at.rect, index, BookOrbitHomeLayout::kMaxBooks - 1);
  }
  return bookRowRect(context.grid, at.rect, index);
}

void drawBookRowCover(const BookOrbitHomePageContext& context, const BookOrbitHomeModel::Row& book, const Rect& slot) {
  if (book.local != nullptr) {
    context.tiles.drawCover(*book.local, slot, false);
    return;
  }
  char path[64];
  BookOrbitHomeStore::coverPath(*book.remote, slot.width, slot.height, path, sizeof(path));
  context.tiles.drawCoverFile(path, slot, false);
}

const char* rowTitle(const BookOrbitHomeModel::Row& book) {
  return book.local != nullptr ? bookTitle(*book.local) : book.remote->title;
}

// A book being read: its cover, its title, and its progress under it. A row narrower than
// a full tile's has the title in the small font and no cloud for a book off the card.
void drawBookRow(const BookOrbitHomePageContext& context, const Rect& row, const BookOrbitHomeModel::Row& book) {
  const BookOrbitHomeTiles& tiles = context.tiles;
  const Rect slot = rowCoverRect(row);
  drawBookRowCover(context, book, slot);
  const int x = slot.x + slot.width + 12;
  const int right = row.x + row.width - 7;
  const int width = right - x;
  const bool narrow = row.width < 200;
  tiles.drawFitted(narrow ? SMALL_FONT_ID : UI_10_FONT_ID, x, row.y + 4, rowTitle(book), width, true);
  if (!narrow && !book.onCard) drawLucideIcon(context.renderer, icon_home_cloud_down_24, right - 66, row.y + 28);
  if (book.progress < 0.0f) return;
  char percent[8];
  formatPercent(book.progress, percent, sizeof(percent));
  const int barWidth = narrow ? width - context.renderer.getTextWidth(SMALL_FONT_ID, percent) - 8 : width - 76;
  tiles.drawProgressBar(x, row.y + 36, barWidth, 7, book.progress / 100.0f);
  tiles.drawRightAligned(SMALL_FONT_ID, right, row.y + 29, percent);
}

// The next book's cover with its percentage beside it and its title under it.
void drawAlsoReadingCell(const BookOrbitHomePageContext& context, const Rect& tile) {
  const BookOrbitHomeTiles& tiles = context.tiles;
  const BookOrbitHomeModel& model = context.model;
  if (model.rowCount == 0) return tiles.drawCell(tile, nullptr, nullptr, nullptr, tr(STR_HOME_ALSO_READING));
  tiles.drawTileFrame(tile);
  const BookOrbitHomeModel::Row& book = model.rows[0];
  // A row's cover, so that both draw the same file.
  const Rect rowCover = rowCoverRect(bookRowRect(context.grid, tile, 0));
  const Rect slot{tile.x + kPad, tile.y + 10, rowCover.width, rowCover.height};
  drawBookRowCover(context, book, slot);
  const int x = slot.x + slot.width + 8;
  if (book.progress >= 0.0f) {
    char percent[8];
    formatPercent(book.progress, percent, sizeof(percent));
    tiles.drawFitted(SMALL_FONT_ID, x, slot.y, percent, tile.x + tile.width - kPad - x, true);
  }
  if (!book.onCard) drawLucideIcon(context.renderer, icon_home_cloud_down_24, x, slot.y + slot.height - kIconSize);
  tiles.drawTileFooter(tile, rowTitle(book));
}

class AlsoReadingWidget final : public BookOrbitHomeWidget {
 public:
  void draw(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at) const override;
  void addStops(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at,
                BookOrbitHomeStops& stops) const override;
  void addCovers(const BookOrbitHomeLayout::Grid& grid, const BookOrbitHomeTile& at,
                 BookOrbitHomeStore::CoverPlan& covers) const override;
};

void AlsoReadingWidget::draw(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at) const {
  const Rect& tile = at.rect;
  const BookOrbitHomeTiles& tiles = context.tiles;
  const BookOrbitHomeModel& model = context.model;
  const Size size = at.size();
  if (size == Size::S1x1) return drawAlsoReadingCell(context, tile);
  char link[24];
  formatAlsoReadingLink(model, link, sizeof(link));
  const int linkWidth = context.renderer.getTextWidth(SMALL_FONT_ID, link);
  tiles.drawTileFrame(tile);
  tiles.drawFitted(UI_10_FONT_ID, tile.x + kPad, tile.y + 7, tr(STR_HOME_ALSO_READING),
                   tile.width - 3 * kPad - linkWidth, true);
  // At the title's height, which centres it in the ring alsoReadingLinkRect() draws.
  tiles.drawRightAligned(SMALL_FONT_ID, tile.x + tile.width - kPad, tile.y + 7, link);
  for (int i = 0; i < alsoReadingRowCount(model, size); i++) {
    drawBookRow(context, alsoReadingRowRect(context, at, i), model.rows[static_cast<size_t>(i)]);
  }
}

void AlsoReadingWidget::addStops(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at,
                                 BookOrbitHomeStops& stops) const {
  const BookOrbitHomeModel& model = context.model;
  const Action linkAction = model.hasAccount ? Action::OpenContinueReading : Action::OpenLibrary;
  const auto addRow = [&](const Rect& rect, const int radius, const int outset, const int i) {
    const BookOrbitHomeModel::Row& row = model.rows[static_cast<size_t>(i)];
    if (row.local != nullptr) {
      stops.add(rect, radius, outset, Action::OpenBook, i + 1);
    } else {
      stops.add(rect, radius, outset, Action::OpenCatalogBook, row.remoteArg);
    }
  };
  // One cell has no room for the link: it opens the next book, or the link without one.
  if (at.size() == Size::S1x1) {
    if (model.rowCount == 0) return stops.add(at.rect, kTileRadius, kRingOutset, linkAction);
    return addRow(at.rect, kTileRadius, kRingOutset, 0);
  }
  // The header's "All (N) >" leads to every book in progress, which the rows cannot hold.
  stops.add(alsoReadingLinkRect(context, at.rect), 6, 0, linkAction);
  for (int i = 0; i < alsoReadingRowCount(model, at.size()); i++) addRow(alsoReadingRowRect(context, at, i), 6, 0, i);
}

// Every size draws the rows' covers, the cell's included.
void AlsoReadingWidget::addCovers(const BookOrbitHomeLayout::Grid& grid, const BookOrbitHomeTile& at,
                                  BookOrbitHomeStore::CoverPlan& covers) const {
  const Rect cover = rowCoverRect(bookRowRect(grid, at.rect, 0));
  covers.add(BookOrbitHomeStore::CoverPlan::List::Rows, alsoReadingRowSlots(at.size()), cover.width, cover.height);
}

}  // namespace

const BookOrbitHomeWidget& BookOrbitHomeWidgets::alsoReading() {
  static constexpr AlsoReadingWidget kWidget;
  return kWidget;
}
