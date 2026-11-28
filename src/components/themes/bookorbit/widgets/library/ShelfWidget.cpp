// One of the two server shelves the BookOrbit settings choose: Discover, Recently added,
// Want to read, a collection or a SmartScope.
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
using BookOrbitHomeLayout::kPad;
using BookOrbitHomeLayout::kRingOutset;
using BookOrbitHomeLayout::kShelfCaptionHeight;
using BookOrbitHomeLayout::kTileRadius;
using BookOrbitHomeLayout::shelfCoverRect;

// The books side by side in a band, as many as the Also reading rows.
constexpr int kRowBooks = BookOrbitHomeLayout::kMaxBooks - 1;

const freeink::Icon& shelfIcon(const BookOrbitHomeShelfKind kind) {
  switch (kind) {
    case BookOrbitHomeShelfKind::DISCOVER:
      break;
    case BookOrbitHomeShelfKind::RECENTLY_ADDED:
      return icon_home_clock_24;
    case BookOrbitHomeShelfKind::WANT_TO_READ:
      return icon_home_bookmark_24;
    case BookOrbitHomeShelfKind::COLLECTION:
      return icon_home_collection_24;
    case BookOrbitHomeShelfKind::SMART_SCOPE:
      return icon_home_scope_24;
  }
  return icon_home_shuffle_24;
}

// A cover of the shelf, with the check of a book already on the card.
void drawShelfCover(const BookOrbitHomePageContext& context, const BookOrbitHomeBook& book, const Rect& slot,
                    const bool onCard) {
  GfxRenderer& renderer = context.renderer;
  char path[64];
  BookOrbitHomeStore::coverPath(book, slot.width, slot.height, path, sizeof(path));
  context.tiles.drawCoverFile(path, slot, false);
  constexpr int kMarkSize = 25;
  if (!onCard || slot.width < 2 * kMarkSize) return;
  const int markX = slot.x + slot.width - kMarkSize - 3;
  const int markY = slot.y + 3;
  renderer.fillRoundedRect(markX, markY, kMarkSize, kMarkSize, kMarkSize / 2, Color::White);
  renderer.drawRoundedRect(markX, markY, kMarkSize, kMarkSize, 1, kMarkSize / 2, true);
  drawLucideIcon(renderer, icon_home_check_24, markX, markY);
}

// How many books a tile this size has room for. A one-row tile has them in book rows,
// their titles beside small covers, which leaves room for fewer of them.
int shelfBookSlots(const Size size) {
  switch (size) {
    case Size::S1x1:
    case Size::S2x1:
      return 1;
    case Size::S2x2:
      return 2;
    case Size::S4x1:
      return kRowBooks;
    case Size::S4x2:
      break;
  }
  return BookOrbitHomeShelf::BOOK_COUNT;
}

int shelfBookCount(const BookOrbitHomeShelf& shelf, const Size size) {
  return std::min<int>(shelf.count, shelfBookSlots(size));
}

bool shelfInRows(const Size size) { return size == Size::S2x1 || size == Size::S4x1; }

Rect shelfBookRect(const BookOrbitHomeLayout::Grid& grid, const BookOrbitHomeTile& at, const int index) {
  if (shelfInRows(at.size())) {
    return BookOrbitHomeLayout::bookColumnRect(grid, at.rect, index, at.size() == Size::S4x1 ? kRowBooks : 1);
  }
  return shelfCoverRect(at.rect, index, at.size() == Size::S2x2 ? 2 : BookOrbitHomeShelf::BOOK_COUNT);
}

// Where a book's cover sits in its rect: beside its title in a band, over its caption
// otherwise.
Rect shelfCoverSlot(const Rect& rect, const Size size) {
  if (shelfInRows(size)) return BookOrbitHomeLayout::rowCoverRect(rect);
  return Rect{rect.x, rect.y, rect.width, rect.height - kShelfCaptionHeight};
}

// The first cover, and how many more books the shelf holds.
void drawShelfCell(const BookOrbitHomePageContext& context, const Rect& tile, const int index) {
  const BookOrbitHomeTiles& tiles = context.tiles;
  const BookOrbitHomeShelf& shelf = context.model.snapshot->shelves[index];
  tiles.drawTileFrame(tile);
  tiles.drawFitted(SMALL_FONT_ID, tile.x + kPad, tile.y + 6, BookOrbitHomeText::shelfTitle(shelf.source),
                   tile.width - 2 * kPad, true);
  if (shelf.count == 0) return;
  // A book row's cover, so that the cell shares its file with the bands.
  const Rect rowCover = BookOrbitHomeLayout::rowCoverRect(BookOrbitHomeLayout::bookRowRect(context.grid, tile, 0));
  const Rect slot{tile.x + kPad, tile.y + tile.height - 10 - rowCover.height, rowCover.width, rowCover.height};
  drawShelfCover(context, shelf.books[0], slot, false);
  if (shelf.count < 2) return;
  char more[8];
  snprintf(more, sizeof(more), "+%d", shelf.count - 1);
  context.renderer.drawText(UI_12_FONT_ID, slot.x + slot.width + 10, slot.y + (slot.height - 30) / 2, more, true,
                            EpdFontFamily::BOLD);
}

class ShelfWidget final : public BookOrbitHomeWidget {
 public:
  void draw(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at) const override;
  void addStops(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at,
                BookOrbitHomeStops& stops) const override;
  void addCovers(const BookOrbitHomeLayout::Grid& grid, const BookOrbitHomeTile& at,
                 BookOrbitHomeStore::CoverPlan& covers) const override;

  // Which of the snapshot's shelves: 0 is the top one.
  explicit constexpr ShelfWidget(const int shelf) : index(shelf) {}

 private:
  int index;
};

void ShelfWidget::draw(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at) const {
  const Rect& tile = at.rect;
  const GfxRenderer& renderer = context.renderer;
  const BookOrbitHomeTiles& tiles = context.tiles;
  const BookOrbitHomeSnapshot* snapshot = context.model.snapshot.get();
  if (!snapshot) return tiles.drawTileFrame(tile);
  const Size size = at.size();
  if (size == Size::S1x1) return drawShelfCell(context, tile, index);
  const BookOrbitHomeShelf& shelf = snapshot->shelves[index];
  const uint8_t onCardMask = context.model.shelfOnCard[index];
  tiles.drawTileHeader(tile, BookOrbitHomeText::shelfTitle(shelf.source), &shelfIcon(shelf.source.kind));

  const int count = shelfBookCount(shelf, size);
  for (int i = 0; i < count; i++) {
    const BookOrbitHomeBook& book = shelf.books[i];
    const Rect rect = shelfBookRect(context.grid, at, i);
    const Rect slot = shelfCoverSlot(rect, size);
    if (shelfInRows(size)) {
      drawShelfCover(context, book, slot, false);
      const int x = slot.x + slot.width + 8;
      const int lineHeight = renderer.getLineHeight(SMALL_FONT_ID);
      int y = rect.y + 3;
      for (const auto& line : renderer.wrappedText(SMALL_FONT_ID, book.title, rect.x + rect.width - 4 - x,
                                                   (rect.height - 3) / lineHeight)) {
        renderer.drawText(SMALL_FONT_ID, x, y, line.c_str());
        y += lineHeight;
      }
      continue;
    }
    drawShelfCover(context, book, slot, (onCardMask & (1u << i)) != 0);
    tiles.drawFitted(SMALL_FONT_ID, slot.x, slot.y + slot.height + 1, book.title, slot.width);
  }
}

void ShelfWidget::addStops(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at,
                           BookOrbitHomeStops& stops) const {
  const BookOrbitHomeSnapshot* snapshot = context.model.snapshot.get();
  if (!snapshot) return;
  const Size size = at.size();
  const int count = shelfBookCount(snapshot->shelves[index], size);
  if (size == Size::S1x1) {
    if (count > 0)
      stops.add(at.rect, kTileRadius, kRingOutset, Action::OpenCatalogBook, BookOrbitHomeModel::shelfArg(index, 0));
    return;
  }
  const bool inRows = shelfInRows(size);
  for (int i = 0; i < count; i++) {
    stops.add(shelfBookRect(context.grid, at, i), inRows ? 6 : 2, inRows ? 0 : kRingOutset, Action::OpenCatalogBook,
              BookOrbitHomeModel::shelfArg(index, i));
  }
}

// The cell draws a book row's cover, like the bands.
void ShelfWidget::addCovers(const BookOrbitHomeLayout::Grid& grid, const BookOrbitHomeTile& at,
                            BookOrbitHomeStore::CoverPlan& covers) const {
  const Size size = at.size();
  const Rect cover = size == Size::S1x1
                         ? BookOrbitHomeLayout::rowCoverRect(BookOrbitHomeLayout::bookRowRect(grid, at.rect, 0))
                         : shelfCoverSlot(shelfBookRect(grid, at, 0), size);
  covers.add(index == 0 ? BookOrbitHomeStore::CoverPlan::List::Shelf1 : BookOrbitHomeStore::CoverPlan::List::Shelf2,
             shelfBookSlots(size), cover.width, cover.height);
}

}  // namespace

const BookOrbitHomeWidget& BookOrbitHomeWidgets::shelf1() {
  static constexpr ShelfWidget kWidget(0);
  return kWidget;
}

const BookOrbitHomeWidget& BookOrbitHomeWidgets::shelf2() {
  static constexpr ShelfWidget kWidget(1);
  return kWidget;
}
