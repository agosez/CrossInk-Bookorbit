// The book being read: its cover and progress, with its title, author and time left as
// the tile grows.
#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>
#include <cstdio>

#include "activities/reader/BookReadingStats.h"
#include "components/themes/bookorbit/BookOrbitHomeModel.h"
#include "components/themes/bookorbit/BookOrbitHomeText.h"
#include "components/themes/bookorbit/widgets/BookOrbitHomeWidget.h"
#include "components/themes/bookorbit/widgets/BookOrbitHomeWidgetRegistry.h"
#include "fontIds.h"

namespace {
using Action = BookOrbitHomeStops::Action;
using Size = BookOrbitHomeSize;
using BookOrbitHomeLayout::heroCoverRect;
using BookOrbitHomeLayout::kBookPad;
using BookOrbitHomeLayout::kPad;
using BookOrbitHomeLayout::kRingOutset;
using BookOrbitHomeLayout::squareHeroCoverRect;
using BookOrbitHomeText::bookTitle;
using BookOrbitHomeText::formatPercent;

constexpr int kBookRadius = 12;

// Text centred in a tile, on one line when it fits, wrapped smaller when it does not.
void drawCenteredText(GfxRenderer& renderer, const Rect& tile, const char* text, const bool black) {
  constexpr auto kBold = EpdFontFamily::BOLD;
  const int width = renderer.getTextWidth(UI_12_FONT_ID, text, kBold);
  if (width <= tile.width - 2 * kPad) {
    renderer.drawText(UI_12_FONT_ID, tile.x + (tile.width - width) / 2, tile.y + tile.height / 2 - 15, text, black,
                      kBold);
    return;
  }
  const auto lines = renderer.wrappedText(UI_10_FONT_ID, text, tile.width - 2 * kPad, 3, kBold);
  const int lineHeight = renderer.getLineHeight(UI_10_FONT_ID);
  int y = tile.y + (tile.height - static_cast<int>(lines.size()) * lineHeight) / 2;
  for (const auto& line : lines) {
    const int lineWidth = renderer.getTextWidth(UI_10_FONT_ID, line.c_str(), kBold);
    renderer.drawText(UI_10_FONT_ID, tile.x + (tile.width - lineWidth) / 2, y, line.c_str(), black, kBold);
    y += lineHeight;
  }
}

// The current book's time left, from the forecast or else the book's own stats. False
// when neither knows.
bool formatTimeLeft(const BookOrbitHomeModel& model, char* out, const size_t outSize) {
  const BookOrbitHomeReadingData& reading = model.reading;
  const BookReadingStats* stats = model.data.currentBookStats;
  if (!reading.hasForecast && (stats == nullptr || stats->estimatedTimeLeftSeconds == 0)) return false;
  char duration[16];
  formatCompactReadingDuration(reading.hasForecast ? reading.estimatedSecondsLeft : stats->estimatedTimeLeftSeconds,
                               duration, sizeof(duration));
  snprintf(out, outSize, tr(STR_HOME_LEFT_FORMAT), duration);
  return true;
}

// A white bar across width with the percentage at its end, on the current book's black.
void drawBookProgress(const BookOrbitHomePageContext& context, const int x, const int barY, const int width,
                      const float progress) {
  char percent[8];
  formatPercent(progress, percent, sizeof(percent));
  const int percentWidth = context.renderer.getTextWidth(UI_10_FONT_ID, percent, EpdFontFamily::BOLD);
  context.tiles.drawProgressBar(x, barY, width - percentWidth - 12, 8, progress / 100.0f, false);
  context.renderer.drawText(UI_10_FONT_ID, x + width - percentWidth, barY - 8, percent, false, EpdFontFamily::BOLD);
}

// Today's tile: the cover, the title over two lines, the author and chapter, then the
// progress, a Resume pill and the time left.
void drawBookFull(const BookOrbitHomePageContext& context, const Rect& tile, const Rect& slot, const RecentBook& book) {
  const GfxRenderer& renderer = context.renderer;
  const BookOrbitHomeTiles& tiles = context.tiles;
  const BookOrbitHomeSource& data = context.model.data;
  tiles.drawCover(book, slot, true);

  const int x = slot.x + slot.width + 14;
  const int width = tile.x + tile.width - 14 - x;
  int y = tile.y + 11;
  renderer.drawText(SMALL_FONT_ID, x, y, tr(STR_HOME_READING), false);
  y += 21;
  for (const auto& line : renderer.wrappedText(UI_12_FONT_ID, bookTitle(book), width, 2, EpdFontFamily::BOLD)) {
    renderer.drawText(UI_12_FONT_ID, x, y, line.c_str(), false, EpdFontFamily::BOLD);
    y += 28;
  }
  y += 1;
  if (!book.author.empty()) {
    tiles.drawFitted(UI_10_FONT_ID, x, y, book.author.c_str(), width, false, false);
    y += 25;
  }
  if (data.chapterTitle != nullptr && !data.chapterTitle->empty()) {
    tiles.drawFitted(SMALL_FONT_ID, x, y, data.chapterTitle->c_str(), width, false, false);
  }

  constexpr int pillHeight = 36;
  const int pillY = tile.y + tile.height - kBookPad - pillHeight;
  if (data.currentBookProgress >= 0.0f) drawBookProgress(context, x, pillY - 22, width, data.currentBookProgress);

  const char* resume = tr(STR_HOME_RESUME);
  const int pillWidth = renderer.getTextWidth(UI_10_FONT_ID, resume, EpdFontFamily::BOLD) + 34;
  renderer.fillRoundedRect(x, pillY, pillWidth, pillHeight, pillHeight / 2, Color::White);
  renderer.drawText(UI_10_FONT_ID, x + 17, pillY + 5, resume, true, EpdFontFamily::BOLD);

  char left[32];
  if (formatTimeLeft(context.model, left, sizeof(left))) {
    const int leftX = x + pillWidth + 10;
    tiles.drawFitted(SMALL_FONT_ID, leftX, pillY + 8, left, tile.x + tile.width - 14 - leftX, false, false);
  }
}

// The cover over the title and author, beside the percentage, its bar and the time left.
void drawBookSquare(const BookOrbitHomePageContext& context, const Rect& tile, const Rect& slot,
                    const RecentBook& book) {
  const GfxRenderer& renderer = context.renderer;
  const BookOrbitHomeTiles& tiles = context.tiles;
  const BookOrbitHomeSource& data = context.model.data;
  tiles.drawCover(book, slot, true);

  const int x = slot.x + slot.width + 12;
  const int width = tile.x + tile.width - kBookPad - x;
  renderer.drawText(SMALL_FONT_ID, x, slot.y, tr(STR_HOME_READING), false);
  if (data.currentBookProgress >= 0.0f) {
    char percent[8];
    formatPercent(data.currentBookProgress, percent, sizeof(percent));
    renderer.drawText(UI_12_FONT_ID, x, slot.y + 22, percent, false, EpdFontFamily::BOLD);
    tiles.drawProgressBar(x, slot.y + 58, width, 8, data.currentBookProgress / 100.0f, false);
  }
  char left[32];
  if (formatTimeLeft(context.model, left, sizeof(left))) {
    tiles.drawFitted(SMALL_FONT_ID, x, slot.y + 72, left, width, false, false);
  }

  const int textWidth = tile.width - 2 * kBookPad;
  const int y = slot.y + slot.height + 4;
  tiles.drawFitted(UI_10_FONT_ID, tile.x + kBookPad, y, bookTitle(book), textWidth, true, false);
  if (!book.author.empty()) {
    tiles.drawFitted(SMALL_FONT_ID, tile.x + kBookPad, y + 26, book.author.c_str(), textWidth, false, false);
  }
}

// One row of the grid: the cover beside the title, the author, the chapter and time left
// when the tile is wide, and the progress along the bottom.
void drawBookBand(const BookOrbitHomePageContext& context, const Rect& tile, const Rect& slot, const RecentBook& book,
                  const bool wide) {
  const GfxRenderer& renderer = context.renderer;
  const BookOrbitHomeTiles& tiles = context.tiles;
  const BookOrbitHomeSource& data = context.model.data;
  tiles.drawCover(book, slot, true);

  const int x = slot.x + slot.width + 12;
  const int width = tile.x + tile.width - kBookPad - x;
  int y = tile.y + 9;
  const auto title = renderer.wrappedText(UI_10_FONT_ID, bookTitle(book), width, wide ? 1 : 2, EpdFontFamily::BOLD);
  for (const auto& line : title) {
    renderer.drawText(UI_10_FONT_ID, x, y, line.c_str(), false, EpdFontFamily::BOLD);
    y += 25;
  }
  if (!book.author.empty() && title.size() < 2) {
    tiles.drawFitted(SMALL_FONT_ID, x, y, book.author.c_str(), width, false, false);
    y += 21;
  }
  if (wide) {
    char left[32];
    int chapterWidth = width;
    if (formatTimeLeft(context.model, left, sizeof(left))) {
      const int leftWidth = renderer.getTextWidth(SMALL_FONT_ID, left);
      renderer.drawText(SMALL_FONT_ID, x + width - leftWidth, y, left, false);
      chapterWidth -= leftWidth + 12;
    }
    if (data.chapterTitle != nullptr && !data.chapterTitle->empty()) {
      tiles.drawFitted(SMALL_FONT_ID, x, y, data.chapterTitle->c_str(), chapterWidth, false, false);
    }
  }
  if (data.currentBookProgress >= 0.0f) {
    drawBookProgress(context, x, tile.y + tile.height - kBookPad - 8, width, data.currentBookProgress);
  }
}

// The cover, and the progress as a bar running up beside it.
void drawBookCell(const BookOrbitHomePageContext& context, const Rect& tile, const Rect& slot, const RecentBook& book) {
  GfxRenderer& renderer = context.renderer;
  context.tiles.drawCover(book, slot, true);
  const float progress = context.model.data.currentBookProgress;
  if (progress < 0.0f) return;
  constexpr int kBarWidth = 8;
  const int x = (slot.x + slot.width + tile.x + tile.width - kBarWidth) / 2;
  renderer.drawRoundedRect(x, slot.y, kBarWidth, slot.height, 1, kBarWidth / 2, false);
  const int fill = std::max(
      kBarWidth,
      static_cast<int>(static_cast<float>(slot.height - 2) * std::clamp(progress / 100.0f, 0.0f, 1.0f) + 0.5f));
  if (progress <= 0.0f) return;
  renderer.fillRoundedRect(x + 1, slot.y + slot.height - 1 - fill, kBarWidth - 2, fill, (kBarWidth - 2) / 2,
                           Color::White);
}

// The cover beside the text, as tall as the tile allows; a two-by-two tile keeps two
// lines under it.
Rect coverRect(const BookOrbitHomeTile& at) {
  return at.size() == Size::S2x2 ? squareHeroCoverRect(at.rect) : heroCoverRect(at.rect);
}

class CurrentBookWidget final : public BookOrbitHomeWidget {
 public:
  void draw(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at) const override;
  void addStops(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at,
                BookOrbitHomeStops& stops) const override;
  void addCovers(const BookOrbitHomeLayout::Grid& grid, const BookOrbitHomeTile& at,
                 BookOrbitHomeStore::CoverPlan& covers) const override;
};

void CurrentBookWidget::draw(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at) const {
  const Rect& tile = at.rect;
  context.renderer.fillRoundedRect(tile.x, tile.y, tile.width, tile.height, kBookRadius, Color::Black);
  if (!context.model.hasCurrentBook()) return drawCenteredText(context.renderer, tile, tr(STR_NO_OPEN_BOOK), false);
  const RecentBook& book = context.model.data.books->front();
  const Rect cover = coverRect(at);
  switch (at.size()) {
    case Size::S1x1:
      return drawBookCell(context, tile, cover, book);
    case Size::S2x1:
      return drawBookBand(context, tile, cover, book, false);
    case Size::S4x1:
      return drawBookBand(context, tile, cover, book, true);
    case Size::S2x2:
      return drawBookSquare(context, tile, cover, book);
    case Size::S4x2:
      return drawBookFull(context, tile, cover, book);
  }
}

void CurrentBookWidget::addStops(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at,
                                 BookOrbitHomeStops& stops) const {
  // The current book is what Confirm reopens straight away on the page that shows it first.
  stops.add(at.rect, kBookRadius, kRingOutset, context.model.hasCurrentBook() ? Action::OpenBook : Action::OpenLibrary);
}

void CurrentBookWidget::addCovers(const BookOrbitHomeLayout::Grid&, const BookOrbitHomeTile& at,
                                  BookOrbitHomeStore::CoverPlan& covers) const {
  const Rect cover = coverRect(at);
  covers.add(BookOrbitHomeStore::CoverPlan::List::CurrentBook, 1, cover.width, cover.height);
}

}  // namespace

const BookOrbitHomeWidget& BookOrbitHomeWidgets::currentBook() {
  static constexpr CurrentBookWidget kWidget;
  return kWidget;
}
