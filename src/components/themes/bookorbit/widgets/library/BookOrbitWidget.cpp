// The BookOrbit account: when it last synced, and a sync on Confirm. Without an account,
// a way into the Library.
#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>
#include <cstdio>
#include <ctime>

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
using BookOrbitHomeLayout::kTileRadius;
using BookOrbitHomeText::copyInitial;
using BookOrbitHomeText::formatCount;

// How long ago the snapshot was fetched: empty when the clock was not set, or set back.
void formatSyncAge(const BookOrbitHomeSnapshot& snapshot, char* out, const size_t outSize) {
  out[0] = '\0';
  const time_t now = time(nullptr);
  if (snapshot.generatedAt == 0 || now < static_cast<time_t>(snapshot.generatedAt)) return;
  const uint32_t minutes = static_cast<uint32_t>(now - snapshot.generatedAt) / 60u;
  if (minutes < 60) {
    snprintf(out, outSize, "%lu min", static_cast<unsigned long>(minutes));
  } else if (minutes < 48u * 60u) {
    BookOrbitHomeText::formatHours(minutes / 60u, out, outSize);
  } else {
    char dayInitial[5];
    copyInitial(tr(STR_HOME_DAYS), 0, dayInitial, sizeof(dayInitial));
    snprintf(out, outSize, "%lu %s", static_cast<unsigned long>(minutes / (24u * 60u)), dayInitial);
  }
}

void drawSyncAge(const BookOrbitHomePageContext& context, const Rect& tile) {
  const BookOrbitHomeTiles& tiles = context.tiles;
  const BookOrbitHomeSnapshot* snapshot = context.model.snapshot.get();
  const int y = tile.y + 37;
  if (!snapshot) {
    tiles.drawFitted(UI_10_FONT_ID, tile.x + kPad, y, tr(STR_HOME_NOT_SYNCED), tile.width - 2 * kPad);
    return;
  }
  char age[16];
  formatSyncAge(*snapshot, age, sizeof(age));
  if (age[0] == '\0') return;
  char text[32];
  snprintf(text, sizeof(text), tr(STR_HOME_SYNCED_AGO_FORMAT), age);
  tiles.drawFitted(UI_12_FONT_ID, tile.x + kPad, y - 2, text, tile.width - 2 * kPad, true);
}

class BookOrbitWidget final : public BookOrbitHomeWidget {
 public:
  void draw(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at) const override;
  void addStops(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at,
                BookOrbitHomeStops& stops) const override;
};

void BookOrbitWidget::draw(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at) const {
  const Rect& tile = at.rect;
  const BookOrbitHomeTiles& tiles = context.tiles;
  const BookOrbitHomeModel& model = context.model;
  const Size size = at.size();
  if (!model.hasAccount) {
    if (size == Size::S1x1) return tiles.drawCell(tile, &icon_home_books_24, nullptr, nullptr, tr(STR_LIBRARY));
    tiles.drawTileHeader(tile, tr(STR_LIBRARY), &icon_home_books_24);
    tiles.drawTileFooter(tile, tr(STR_BROWSE));
    return;
  }
  const BookOrbitHomeSnapshot* snapshot = model.snapshot.get();
  if (size == Size::S1x1) {
    char age[16] = "-";
    if (snapshot) formatSyncAge(*snapshot, age, sizeof(age));
    return tiles.drawCell(tile, &icon_home_refresh_24, age[0] != '\0' ? age : "-", nullptr, tr(STR_BOOKORBIT));
  }
  tiles.drawTileHeader(tile, tr(STR_BOOKORBIT), &icon_home_refresh_24);
  drawSyncAge(context, tile);
  tiles.drawTileFooter(tile, tr(STR_HOME_SYNC_NOW));
  if (!snapshot || snapshot->displayName[0] == '\0') return;
  switch (size) {
    case Size::S1x1:
    case Size::S2x1:
      return;
    case Size::S4x1:
      tiles.drawRightAligned(UI_10_FONT_ID, tile.x + tile.width - kPad, tile.y + 37, snapshot->displayName);
      return;
    case Size::S2x2:
    case Size::S4x2:
      break;
  }
  tiles.drawFitted(UI_10_FONT_ID, tile.x + kPad, tile.y + 68, snapshot->displayName, tile.width - 2 * kPad);
  if (size != Size::S4x2) return;
  char books[12] = "-";
  if (snapshot->totalBooks >= 0) formatCount(static_cast<uint32_t>(snapshot->totalBooks), books, sizeof(books));
  char reading[12] = "-";
  if (snapshot->continueTotal >= 0)
    formatCount(static_cast<uint32_t>(snapshot->continueTotal), reading, sizeof(reading));
  const char* values[] = {books, reading};
  const char* labels[] = {tr(STR_HOME_BOOKS), tr(STR_HOME_READING)};
  const int valueY = tile.y + 110;
  tiles.drawMetricColumns(tile, valueY, valueY, valueY + 50, values, labels, 2);
}

void BookOrbitWidget::addStops(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at,
                               BookOrbitHomeStops& stops) const {
  stops.add(at.rect, kTileRadius, kRingOutset, context.model.hasAccount ? Action::Refresh : Action::OpenLibrary);
}

}  // namespace

const BookOrbitHomeWidget& BookOrbitHomeWidgets::bookOrbit() {
  static constexpr BookOrbitWidget kWidget;
  return kWidget;
}
