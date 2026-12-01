#include "BookOrbitHomeUi.h"

#include <FontCacheManager.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "BookOrbitHomeCovers.h"
#include "BookOrbitHomeText.h"
#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "components/TouchRegistry.h"
#include "components/UITheme.h"
#include "components/UiAppHelpers.h"
#include "components/icons/bookOrbitHomeIcons.h"
#include "components/themes/bookorbit/widgets/BookOrbitHomeWidget.h"
#include "components/themes/bookorbit/widgets/BookOrbitHomeWidgetRegistry.h"
#include "fontIds.h"

namespace {
using BookOrbitHomeLayout::kMargin;
using BookOrbitHomeLayout::kRingWidth;
using BookOrbitHomePages::Widget;

constexpr int kTopBarHeight = 22;

const char* greeting(const ReadingStatsDateTime& now) {
  if (now.hour >= 5 && now.hour < 12) return tr(STR_HOME_GOOD_MORNING);
  if (now.hour >= 12 && now.hour < 18) return tr(STR_HOME_GOOD_AFTERNOON);
  return tr(STR_HOME_GOOD_EVENING);
}

void drawDottedFrame(const GfxRenderer& renderer, const Rect& rect) {
  constexpr int kDot = 4;
  for (int x = rect.x + 2; x < rect.x + rect.width - 2; x += kDot) {
    renderer.drawPixel(x, rect.y);
    renderer.drawPixel(x, rect.y + rect.height - 1);
  }
  for (int y = rect.y + 2; y < rect.y + rect.height - 2; y += kDot) {
    renderer.drawPixel(rect.x, y);
    renderer.drawPixel(rect.x + rect.width - 1, y);
  }
}

// Room for " 9" after the name, cut on a character boundary as the store cuts names.
void cutForNumber(char (&name)[BookOrbitHomePages::kNameSize]) {
  size_t length = std::min(strlen(name), sizeof(name) - 3);
  while (length > 0 && (static_cast<uint8_t>(name[length]) & 0xC0) == 0x80) length--;
  name[length] = '\0';
}
}  // namespace

BookOrbitHomeUi::BookOrbitHomeUi(GfxRenderer& renderer, const MappedInputManager& mappedInput)
    : renderer(renderer), mappedInput(mappedInput) {}

void BookOrbitHomeUi::begin(const Source& source) {
  BookOrbitHomePages::load(config);
  layOut(source);
}

void BookOrbitHomeUi::drawPreview(const Source& source, const BookOrbitHomePages::Config& shown, const int page) {
  config = shown;
  layOut(source);
  stops.showPage(page);
  paintPage(page);
  if (auto* fontCache = renderer.getFontCacheManager()) fontCache->clearCache();
}

void BookOrbitHomeUi::layOut(const Source& source) {
  showRing = !mappedInput.hasTouch();
  // SETTINGS is read here and in render(), never in the model: GCC inlines a store's
  // getInstance(), static constructor and all, into a file that calls it only once,
  // which costs the C3 about 500 bytes of flash per such file.
  model.load(source, SETTINGS.shouldTrackReadingStats());
  layout = BookOrbitHomeLayout::grid(renderer);

  editedPage = -1;
  drawnLayout = -1;
  const BookOrbitHomeSnapshot* snapshot = model.snapshot.get();
  BookOrbitHomePages::DefaultInputs inputs;
  inputs.stats = model.showStats;
  inputs.badge = snapshot && snapshot->badgeThreshold > 0;
  inputs.highlight = snapshot && snapshot->highlightText[0] != '\0';
  bool showsCard = false;
  for (int i = 0; i < BookOrbitHomePages::kMaxPages; i++) {
    pages[static_cast<size_t>(i)] = BookOrbitHomePages::shownPage(config, i, inputs);
    if (!pageShown(i)) continue;
    const BookOrbitHomePages::Page& page = pages[static_cast<size_t>(i)];
    for (int slot = 0; slot < BookOrbitHomePages::slotCount(config, page.layout); slot++) {
      showsCard = showsCard || page.widgets[slot] == Widget::Card;
    }
  }
  if (showsCard) model.loadCard();

  buildStops();
  repaintRequested = true;
}

// The page being edited has a stop per slot instead of its widgets' own, and the page a
// layout is drawn over a stop per cell.
void BookOrbitHomeUi::buildStops() {
  static_assert(BookOrbitHomeStops::MAX_PAGES == BookOrbitHomePages::kMaxPages, "a stop page per page");
  std::array<bool, BookOrbitHomePages::kMaxPages> shown{};
  for (int i = 0; i < BookOrbitHomePages::kMaxPages; i++) shown[static_cast<size_t>(i)] = pageShown(i);
  // Read before the reset: the drawing stays on the page it started on.
  const int drawnOn = pageOnScreen();
  stops.reset(shown);
  const BookOrbitHomePageContext context = pageContext();
  for (int i = 0; i < BookOrbitHomePages::kMaxPages; i++) {
    stops.startPage(i);
    if (!shown[static_cast<size_t>(i)]) continue;
    if (drawing() && i == drawnOn) {
      addCellStops();
    } else if (i != editedPage) {
      addPageStops(context, i);
    } else {
      for (int slot = 0; slot < BookOrbitHomePages::slotCount(config, pages[static_cast<size_t>(i)].layout); slot++) {
        stops.add(tileAt(i, slot).rect, BookOrbitHomeLayout::kTileRadius, BookOrbitHomeLayout::kRingOutset,
                  Action::EditSlot, slot);
      }
    }
  }
  stops.startPage(BookOrbitHomePages::kMaxPages);
}

// Every cell in reading order, so a cell's stop is its number on the page.
void BookOrbitHomeUi::addCellStops() {
  for (int row = 0; row < BookOrbitHomePages::kRows; row++) {
    for (int column = 0; column < BookOrbitHomePages::kColumns; column++) {
      stops.add(BookOrbitHomeLayout::cell(layout, column, row), BookOrbitHomeLayout::kTileRadius,
                BookOrbitHomeLayout::kRingOutset, Action::EditCell, row * BookOrbitHomePages::kColumns + column);
    }
  }
}

BookOrbitHomePageContext BookOrbitHomeUi::pageContext() const {
  return BookOrbitHomePageContext{renderer, BookOrbitHomeTiles(renderer), model, layout, showRing};
}

bool BookOrbitHomeUi::pageShown(const int page) const {
  return page >= 0 && page < config.pageCount && templateShown(config.pages[page].origin);
}

// A Library page needs a snapshot and a Stats page tracked reading, whatever they show.
// Home and the pages started empty always show.
bool BookOrbitHomeUi::templateShown(const BookOrbitHomePages::Template origin) const {
  switch (origin) {
    case BookOrbitHomePages::Template::Library:
      return model.snapshot != nullptr;
    case BookOrbitHomePages::Template::Stats:
      return model.showStats;
    case BookOrbitHomePages::Template::Home:
    case BookOrbitHomePages::Template::Empty:
    case BookOrbitHomePages::Template::Count:
      break;
  }
  return true;
}

// A failed save is logged by the store, and begin() then shows the pages as they were.
void BookOrbitHomeUi::savePages() { BookOrbitHomePages::save(config); }

void BookOrbitHomeUi::showPage(const int page) {
  stops.showPage(page);
  repaintRequested = true;
}

bool BookOrbitHomeUi::pageCustomised() const {
  return (config.pages[pageOnScreen()].flags & BookOrbitHomePages::PAGE_CUSTOM) != 0;
}

void BookOrbitHomeUi::resetPage() {
  BookOrbitHomePages::PageEntry& entry = config.pages[pageOnScreen()];
  entry.flags = 0;
  entry.page = BookOrbitHomePages::Page{};
  savePages();
}

int BookOrbitHomeUi::addPage(const BookOrbitHomePages::Template origin, const char* name) {
  const int page = pageOnScreen() + 1;
  // A name left as the template's follows the language.
  char standard[BookOrbitHomePages::kNameSize];
  newPageName(origin, standard, sizeof(standard));
  const char* kept = name == nullptr || strcmp(name, standard) == 0 ? "" : name;
  if (!BookOrbitHomePages::insertPage(config, page, origin, kept)) return -1;
  keepNameApart(page);
  LOG_INF("HOME", "Adding Home page %d (template %u)", page + 1, static_cast<unsigned>(origin));
  savePages();
  return page;
}

// A name another page shows takes the first number that sets it apart, "Library 2".
void BookOrbitHomeUi::keepNameApart(const int page) {
  if (!BookOrbitHomeText::pageNameTaken(config, page)) return;
  char base[BookOrbitHomePages::kNameSize];
  pageName(page, base, sizeof(base));
  cutForNumber(base);
  char numbered[BookOrbitHomePages::kNameSize];
  for (int number = 2; number <= BookOrbitHomePages::kMaxPages; number++) {
    snprintf(numbered, sizeof(numbered), "%s %d", base, number);
    BookOrbitHomePages::renamePage(config, page, numbered);
    if (!BookOrbitHomeText::pageNameTaken(config, page)) return;
  }
}

// A page called by its number takes another one when moved or when a page before it goes,
// which another page can have as its own name.
void BookOrbitHomeUi::keepNamesApart() {
  for (int page = 1; page < config.pageCount; page++) keepNameApart(page);
}

void BookOrbitHomeUi::renamePage(const char* name) {
  const int page = pageOnScreen();
  repaintRequested = true;
  const BookOrbitHomePages::PageEntry& entry = config.pages[page];
  // Cleared, then compared with the name the page would have without one.
  char saved[BookOrbitHomePages::kNameSize];
  memcpy(saved, entry.name, sizeof(saved));
  BookOrbitHomePages::renamePage(config, page, "");
  char standard[BookOrbitHomePages::kNameSize];
  pageName(page, standard, sizeof(standard));
  BookOrbitHomePages::renamePage(config, page, name == nullptr || strcmp(name, standard) == 0 ? "" : name);
  keepNameApart(page);
  if (strcmp(saved, entry.name) != 0) savePages();
}

void BookOrbitHomeUi::deletePage() {
  const int page = pageOnScreen();
  if (!BookOrbitHomePages::removePage(config, page)) return;
  keepNamesApart();
  LOG_INF("HOME", "Deleting Home page %d", page + 1);
  savePages();
}

int BookOrbitHomeUi::pageMoveTarget(const int delta) const {
  const int page = pageOnScreen();
  const int step = delta < 0 ? -1 : 1;
  if (page < 1 || delta == 0) return -1;
  for (int other = page + step; other >= 1 && other < config.pageCount; other += step) {
    if (pageShown(other)) return other;
  }
  return -1;
}

int BookOrbitHomeUi::movePageOnScreen(const int delta) {
  const int from = pageOnScreen();
  const int to = pageMoveTarget(delta);
  if (to < 0 || !BookOrbitHomePages::movePage(config, from, to)) return -1;
  keepNamesApart();
  LOG_INF("HOME", "Moving Home page %d to %d", from + 1, to + 1);
  savePages();
  return to;
}

void BookOrbitHomeUi::restoreDefaults() {
  BookOrbitHomePages::clear(config);
  LOG_INF("HOME", "Restoring the default Home pages");
  savePages();
}

void BookOrbitHomeUi::pageName(const int page, char* out, const size_t size) const {
  BookOrbitHomeText::formatPageName(config, page, out, size);
}

void BookOrbitHomeUi::newPageName(const BookOrbitHomePages::Template origin, char* out, const size_t size) const {
  if (origin == BookOrbitHomePages::Template::Library) {
    snprintf(out, size, "%s", tr(STR_LIBRARY));
  } else if (origin == BookOrbitHomePages::Template::Stats) {
    snprintf(out, size, "%s", tr(STR_HOME_STATS));
  } else {
    snprintf(out, size, tr(STR_HOME_PAGE_NUMBER_FORMAT), pageOnScreen() + 2);
  }
}

void BookOrbitHomeUi::startEditing() {
  editedPage = pageOnScreen();
  const BookOrbitHomePages::Page& page = pages[static_cast<size_t>(editedPage)];
  pageBeforeEdit = page;
  std::copy(std::begin(page.widgets), std::end(page.widgets), editedWidgets.begin());
  std::copy(std::begin(page.shelves), std::end(page.shelves), editedShelves.begin());
  buildStops();
  repaintRequested = true;
}

void BookOrbitHomeUi::changeLayout(const int delta) {
  if (!editing()) return;
  BookOrbitHomePages::Page& page = pages[static_cast<size_t>(editedPage)];
  page.layout =
      BookOrbitHomePages::layoutAtPosition(config, BookOrbitHomePages::layoutPosition(config, page.layout) + delta);
  const int slots = BookOrbitHomePages::slotCount(config, page.layout);
  for (int slot = 0; slot < BookOrbitHomePages::kMaxSlots; slot++) {
    page.widgets[slot] = slot < slots ? editedWidgets[static_cast<size_t>(slot)] : Widget::None;
    page.shelves[slot] = slot < slots ? editedShelves[static_cast<size_t>(slot)] : 0;
  }
  // The ring stays on the same slot number, or the last one.
  const Stop* selected = stops.selectedStop();
  const int slot = selected != nullptr ? selected->arg : 0;
  buildStops();
  stops.select(slot);
  repaintRequested = true;
}

BookOrbitHomePages::Widget BookOrbitHomeUi::slotWidget(const int slot) const {
  if (!editing() || slot < 0 || slot >= BookOrbitHomePages::kMaxSlots) return Widget::None;
  return pages[static_cast<size_t>(editedPage)].widgets[slot];
}

void BookOrbitHomeUi::setSlotWidget(const int slot, const Widget widget) {
  if (!editing() || slot < 0 || slot >= BookOrbitHomePages::kMaxSlots) return;
  editedWidgets[static_cast<size_t>(slot)] = widget;
  editedShelves[static_cast<size_t>(slot)] = 0;
  BookOrbitHomePages::Page& page = pages[static_cast<size_t>(editedPage)];
  page.widgets[slot] = widget;
  page.shelves[slot] = 0;
  repaintRequested = true;
}

const BookOrbitHomeShelfSource* BookOrbitHomeUi::slotShelf(const int slot) const {
  if (slotWidget(slot) != Widget::Shelf) return nullptr;
  return &BookOrbitHomeCovers::shelfSource(config, pages[static_cast<size_t>(editedPage)].shelves[slot]);
}

// Where the edited slot finds that source: an entry that already holds it, the settings'
// own, or a free one. -1 when the pages would list more different shelves than a sync
// fetches, those of pages not shown included: they keep their entries.
int BookOrbitHomeUi::shelfFor(const BookOrbitHomeShelfSource& source, const int slot) const {
  using BookOrbitHomePages::kMaxShelves;
  std::array<const BookOrbitHomeShelfSource*, kMaxShelves> listed{};
  size_t listedCount = 0;
  const auto list = [&](const BookOrbitHomeShelfSource& shelf) {
    for (size_t i = 0; i < listedCount; i++) {
      if (listed[i]->sameAs(shelf)) return true;
    }
    if (listedCount >= listed.size()) return false;
    listed[listedCount++] = &shelf;
    return true;
  };
  std::array<bool, kMaxShelves> used{};
  bool fits = list(source);
  for (int i = 0; i < config.pageCount; i++) {
    const BookOrbitHomePages::Page& page = pages[static_cast<size_t>(i)];
    for (int s = 0; s < BookOrbitHomePages::kMaxSlots; s++) {
      if (i == editedPage && s == slot) continue;
      // The edited page keeps its widgets past the layout, which hold their entries.
      const bool edited = i == editedPage;
      const Widget widget = edited ? editedWidgets[static_cast<size_t>(s)] : page.widgets[s];
      const uint8_t shelf = edited ? editedShelves[static_cast<size_t>(s)] : page.shelves[s];
      if (widget != Widget::Shelf) continue;
      if (shelf < kMaxShelves) used[shelf] = true;
      if (s < BookOrbitHomePages::slotCount(config, page.layout)) {
        fits = list(BookOrbitHomeCovers::shelfSource(config, shelf)) && fits;
      }
    }
  }
  if (!fits) return -1;
  const auto* held = std::find_if(std::begin(config.shelves), std::end(config.shelves),
                                  [&source](const BookOrbitHomeShelfSource& shelf) { return shelf.sameAs(source); });
  if (held != std::end(config.shelves)) return static_cast<int>(held - std::begin(config.shelves));
  using BookOrbitHomePages::kDefaultBottomShelf;
  using BookOrbitHomePages::kDefaultTopShelf;
  if (BookOrbitHomeCovers::shelfSource(config, kDefaultTopShelf).sameAs(source)) return kDefaultTopShelf;
  if (BookOrbitHomeCovers::shelfSource(config, kDefaultBottomShelf).sameAs(source)) return kDefaultBottomShelf;
  const auto freeEntry = std::find(used.begin(), used.end(), false);
  return freeEntry != used.end() ? static_cast<int>(freeEntry - used.begin()) : -1;
}

bool BookOrbitHomeUi::setSlotShelf(const int slot, const BookOrbitHomeShelfSource& source) {
  if (!editing() || slot < 0 || slot >= BookOrbitHomePages::kMaxSlots) return false;
  const int shelf = shelfFor(source, slot);
  if (shelf < 0) {
    LOG_INF("HOME", "No room for shelf kind %d %s", static_cast<int>(source.kind), source.id);
    return false;
  }
  // The name as the last refresh of the lists gave it.
  if (shelf < BookOrbitHomePages::kMaxShelves) config.shelves[shelf] = source;
  editedWidgets[static_cast<size_t>(slot)] = Widget::Shelf;
  editedShelves[static_cast<size_t>(slot)] = static_cast<uint8_t>(shelf);
  BookOrbitHomePages::Page& page = pages[static_cast<size_t>(editedPage)];
  page.widgets[slot] = Widget::Shelf;
  page.shelves[slot] = static_cast<uint8_t>(shelf);
  repaintRequested = true;
  return true;
}

bool BookOrbitHomeUi::finishEditing() {
  if (!editing()) return false;
  const auto index = static_cast<size_t>(editedPage);
  editedPage = -1;
  const BookOrbitHomePages::Page& page = pages[index];
  if (page.layout == pageBeforeEdit.layout &&
      std::equal(std::begin(page.widgets), std::end(page.widgets), std::begin(pageBeforeEdit.widgets)) &&
      std::equal(std::begin(page.shelves), std::end(page.shelves), std::begin(pageBeforeEdit.shelves))) {
    buildStops();
    repaintRequested = true;
    return false;
  }
  config.pages[index].page = page;
  config.pages[index].flags |= BookOrbitHomePages::PAGE_CUSTOM;
  LOG_INF("HOME", "Saving Home page %u: layout %u", static_cast<unsigned>(index + 1),
          static_cast<unsigned>(page.layout));
  savePages();
  return true;
}

bool BookOrbitHomeUi::customLayoutExists(const int index) const {
  return index >= 0 && index < BookOrbitHomePages::kMaxCustomLayouts && config.layouts[index].count > 0;
}

bool BookOrbitHomeUi::canAddLayout() const {
  return std::any_of(std::begin(config.layouts), std::end(config.layouts),
                     [](const BookOrbitHomePages::CustomLayout& custom) { return custom.count == 0; });
}

void BookOrbitHomeUi::deleteLayout(const int index) {
  if (!customLayoutExists(index) || layoutInUse(index)) return;
  BookOrbitHomePages::freeLayout(config, index);
  LOG_INF("HOME", "Deleting custom layout %d", index + 1);
  savePages();
}

void BookOrbitHomeUi::customLayoutName(const int index, char* out, const size_t size) const {
  BookOrbitHomeText::formatLayoutName(config, BookOrbitHomePages::customLayout(index), out, size);
}

void BookOrbitHomeUi::renameLayout(const int index, const char* name) {
  if (!customLayoutExists(index)) return;
  const BookOrbitHomePages::CustomLayout& custom = config.layouts[index];
  // Cleared, then compared with its number's name, which follows the language.
  char saved[BookOrbitHomePages::kNameSize];
  memcpy(saved, custom.name, sizeof(saved));
  BookOrbitHomePages::renameLayout(config, index, "");
  char standard[BookOrbitHomePages::kNameSize];
  customLayoutName(index, standard, sizeof(standard));
  BookOrbitHomePages::renameLayout(config, index, name == nullptr || strcmp(name, standard) == 0 ? "" : name);
  keepLayoutNameApart(index);
  if (strcmp(saved, custom.name) == 0) return;
  LOG_INF("HOME", "Renaming custom layout %d", index + 1);
  savePages();
}

// As a page's: "Mosaic 2". Five layouts take at most five numbers past the name.
void BookOrbitHomeUi::keepLayoutNameApart(const int index) {
  if (!BookOrbitHomeText::layoutNameTaken(config, index)) return;
  char base[BookOrbitHomePages::kNameSize];
  customLayoutName(index, base, sizeof(base));
  cutForNumber(base);
  char numbered[BookOrbitHomePages::kNameSize];
  for (int number = 2; number <= BookOrbitHomePages::kMaxCustomLayouts + 1; number++) {
    snprintf(numbered, sizeof(numbered), "%s %d", base, number);
    BookOrbitHomePages::renameLayout(config, index, numbered);
    if (!BookOrbitHomeText::layoutNameTaken(config, index)) return;
  }
}

bool BookOrbitHomeUi::startDrawing(int index) {
  if (index < 0) {
    // The first free number, from the layout the page shows.
    const auto* custom = std::find_if(std::begin(config.layouts), std::end(config.layouts),
                                      [](const BookOrbitHomePages::CustomLayout& other) { return other.count == 0; });
    if (custom == std::end(config.layouts)) return false;
    index = static_cast<int>(custom - std::begin(config.layouts));
    const BookOrbitHomePages::Layout shown = pages[static_cast<size_t>(pageOnScreen())].layout;
    const int count = std::min(BookOrbitHomePages::slotCount(config, shown), BookOrbitHomePages::kMaxSlots);
    for (int i = 0; i < BookOrbitHomePages::kMaxSlots; i++)
      draft.slots[i] = BookOrbitHomePages::slotAt(config, shown, i);
    draft.count = static_cast<uint8_t>(count);
    memset(draft.name, 0, sizeof(draft.name));
  } else if (customLayoutExists(index)) {
    draft = config.layouts[index];
  } else {
    return false;
  }
  drawnLayout = index;
  buildStops();
  repaintRequested = true;
  return true;
}

void BookOrbitHomeUi::moveCell(const int columns, const int rows) {
  if (!drawing()) return;
  using BookOrbitHomePages::kColumns;
  using BookOrbitHomePages::kRows;
  const Stop* selected = stops.selectedStop();
  const int cell = selected != nullptr ? selected->arg : 0;
  const int column = ((cell % kColumns + columns) % kColumns + kColumns) % kColumns;
  const int row = ((cell / kColumns + rows) % kRows + kRows) % kRows;
  stops.select(row * kColumns + column);
  // The ring crosses the tiles' frames, which a ring move would leave broken.
  repaintRequested = true;
}

BookOrbitHomePages::Slot BookOrbitHomeUi::cellTile(const int cell) const {
  const int tile =
      BookOrbitHomePages::tileAt(draft, cell % BookOrbitHomePages::kColumns, cell / BookOrbitHomePages::kColumns);
  return drawing() && tile >= 0 ? draft.slots[tile] : BookOrbitHomePages::Slot{0, 0, 0, 0};
}

bool BookOrbitHomeUi::placeTile(const int cell, const int columns, const int rows) {
  if (!drawing()) return false;
  const BookOrbitHomePages::Slot tile = BookOrbitHomePages::tileFor(cell % BookOrbitHomePages::kColumns,
                                                                    cell / BookOrbitHomePages::kColumns, columns, rows);
  if (!BookOrbitHomePages::placeTile(draft, tile)) return false;
  repaintRequested = true;
  return true;
}

void BookOrbitHomeUi::removeTile(const int cell) {
  if (!drawing()) return;
  BookOrbitHomePages::removeTile(draft, BookOrbitHomePages::tileAt(draft, cell % BookOrbitHomePages::kColumns,
                                                                   cell / BookOrbitHomePages::kColumns));
  repaintRequested = true;
}

// A layout left without a tile keeps what it was, or is never made. The pages it already
// lays out lose the widgets of the slots it no longer has.
bool BookOrbitHomeUi::finishDrawing() {
  if (!drawing()) return false;
  const int index = drawnLayout;
  drawnLayout = -1;
  BookOrbitHomePages::CustomLayout& custom = config.layouts[index];
  const bool same =
      draft.count == custom.count &&
      std::equal(draft.slots, draft.slots + draft.count, custom.slots,
                 [](const BookOrbitHomePages::Slot& a, const BookOrbitHomePages::Slot& b) {
                   return a.column == b.column && a.row == b.row && a.columns == b.columns && a.rows == b.rows;
                 });
  if (draft.count == 0 || same) {
    buildStops();
    repaintRequested = true;
    return false;
  }
  custom = draft;
  const BookOrbitHomePages::Layout drawn = BookOrbitHomePages::customLayout(index);
  for (int i = 0; i < config.pageCount; i++) {
    BookOrbitHomePages::Page& page = config.pages[i].page;
    if ((config.pages[i].flags & BookOrbitHomePages::PAGE_CUSTOM) == 0 || page.layout != drawn) continue;
    for (int slot = custom.count; slot < BookOrbitHomePages::kMaxSlots; slot++) {
      page.widgets[slot] = Widget::None;
      page.shelves[slot] = 0;
    }
  }
  LOG_INF("HOME", "Saving custom layout %d: %u tiles", index + 1, static_cast<unsigned>(custom.count));
  savePages();
  return true;
}

BookOrbitHomeTile BookOrbitHomeUi::tileAt(const int page, const int slot) const {
  return BookOrbitHomeCovers::slotTile(layout, config, pages[static_cast<size_t>(page)], slot);
}

// In slot order, which is the order the buttons walk.
void BookOrbitHomeUi::addPageStops(const BookOrbitHomePageContext& context, const int page) {
  const auto& shown = pages[static_cast<size_t>(page)];
  for (int slot = 0; slot < BookOrbitHomePages::slotCount(config, shown.layout); slot++) {
    const BookOrbitHomeWidget* widget = BookOrbitHomeWidgets::find(shown.widgets[slot]);
    if (widget != nullptr) widget->addStops(context, tileAt(page, slot), stops);
  }
}

void BookOrbitHomeUi::coverPlan(BookOrbitHomeStore::CoverPlan& out) const {
  out.clear();
  for (int i = 0; i < config.pageCount; i++) {
    if (pageShown(i)) BookOrbitHomeCovers::addPage(layout, config, pages[static_cast<size_t>(i)], out);
  }
}

bool BookOrbitHomeUi::shelvesSynced() const {
  if (!model.snapshot) return true;
  for (int i = 0; i < config.pageCount; i++) {
    if (!pageShown(i)) continue;
    const BookOrbitHomePages::Page& page = pages[static_cast<size_t>(i)];
    for (int slot = 0; slot < BookOrbitHomePages::slotCount(config, page.layout); slot++) {
      if (page.widgets[slot] != Widget::Shelf) continue;
      if (model.shelfIndex(BookOrbitHomeCovers::shelfSource(config, page.shelves[slot])) < 0) return false;
    }
  }
  return true;
}

std::string BookOrbitHomeUi::coverPath(const RecentBook& book, const int width, const int height) {
  return BookOrbitHomeTiles::coverPath(book, width, height);
}

uint32_t BookOrbitHomeUi::framebufferHash() const {
  // FNV-1a over 32-bit words: well under a millisecond for 48 KB. It lets render() trust
  // the framebuffer without tracking everything else that can draw into it (popups,
  // child activities, the frontlight panel).
  const uint8_t* buffer = renderer.getFrameBuffer();
  if (buffer == nullptr) return 0;
  const size_t size = renderer.getBufferSize();
  uint32_t hash = 2166136261u;
  for (size_t i = 0; i + sizeof(uint32_t) <= size; i += sizeof(uint32_t)) {
    uint32_t word;
    memcpy(&word, buffer + i, sizeof(word));
    hash = (hash ^ word) * 16777619u;
  }
  return hash;
}

void BookOrbitHomeUi::render(const HalDisplay::RefreshMode refreshMode) {
  const int pageIndexNow = std::clamp(stops.currentPageIndex(), 0, stops.pageCount() - 1);
  const int page = stops.pageAt(pageIndexNow);
  const int stop = showRing ? stops.selectedStopIndex(pageIndexNow) : -1;

  const bool samePage = painted && !repaintRequested && paintedPage == pageIndexNow;
  if (samePage && refreshMode == HalDisplay::FAST_REFRESH && framebufferHash() == paintedHash) {
    registerTouchTargets();
    if (stop == paintedStop) return;
    drawRing(paintedStop, false);
    drawRing(stop, true);
    drawTopBar();
    renderer.displayBuffer(HalDisplay::FAST_REFRESH);
  } else {
    HalDisplay::RefreshMode mode = refreshMode;
    if (painted && paintedPage != pageIndexNow && mode == HalDisplay::FAST_REFRESH) {
      // Page turns repaint a large share of the panel, so they pay the user's refresh
      // cadence like the reader's page turns do.
      if (++pageTurnsSinceHalfRefresh >= SETTINGS.getRefreshFrequency()) {
        pageTurnsSinceHalfRefresh = 0;
        mode = HalDisplay::HALF_REFRESH;
      }
    }
    paintPage(page);
    drawRing(stop, true);
    registerTouchTargets();
    renderer.displayBuffer(mode);
    // The big numbers come from a compressed reader font, whose decompressed glyph group
    // takes about 10 KB. Home has no use for it until the next paint.
    if (auto* fontCache = renderer.getFontCacheManager()) fontCache->clearCache();
  }

  painted = true;
  repaintRequested = false;
  paintedPage = pageIndexNow;
  paintedStop = stop;
  paintedHash = framebufferHash();
}

void BookOrbitHomeUi::registerTouchTargets() const {
  const int currentPage = stops.currentPageIndex();
  const int first = stops.pageFirstStopIndex(currentPage);
  const int count = stops.pageStopCount(currentPage);
  for (int i = first; i < first + count; i++) {
    const Stop& stop = *stops.stopAt(i);
    TouchRegistry::getInstance().add(Rect{stop.x, stop.y, stop.width, stop.height}, i, TouchRegistry::Item);
  }
  if (showRing) return;
  const int footerY = renderer.getScreenHeight() - UITheme::getInstance().getMetrics().buttonHintsHeight - 40;
  const int footerWidth = renderer.getScreenWidth() / 3;
  if (!drawing()) {
    TouchRegistry::getInstance().add(Rect{0, footerY, footerWidth, 40}, TAP_PREVIOUS_PAGE, TouchRegistry::Item);
    TouchRegistry::getInstance().add(Rect{renderer.getScreenWidth() - footerWidth, footerY, footerWidth, 40},
                                     TAP_NEXT_PAGE, TouchRegistry::Item);
  }
  if (editing() || drawing()) {
    TouchRegistry::getInstance().add(Rect{footerWidth, footerY, renderer.getScreenWidth() - 2 * footerWidth, 40},
                                     TAP_DONE, TouchRegistry::Item);
  }
}

void BookOrbitHomeUi::drawRing(const int stopIndex, const bool state) const {
  const Stop* stop = stops.stopAt(stopIndex);
  if (stop == nullptr || !showRing) return;
  const int outset = stop->ringOutset;
  renderer.drawRoundedRect(stop->x - outset, stop->y - outset, stop->width + 2 * outset, stop->height + 2 * outset,
                           kRingWidth, stop->radius + outset, state);
}

void BookOrbitHomeUi::drawTopBar() const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  GUI.drawHeader(
      renderer,
      Rect{0, metrics.topPadding, renderer.getScreenWidth(), kTopBarHeight + UITheme::getTopStatusBarInset(renderer)},
      nullptr);
}

void BookOrbitHomeUi::drawNavigation(const int page) const {
  if (showRing) {
    const auto labels =
        drawing() ? mappedInput.mapLabels(tr(STR_DONE), tr(STR_SELECT), tr(STR_DIR_LEFT), tr(STR_DIR_RIGHT))
        : editing()
            ? mappedInput.mapLabels(tr(STR_DONE), tr(STR_SELECT), tr(STR_HOME_LAYOUT_PREVIOUS),
                                    tr(STR_HOME_LAYOUT_NEXT))
            : mappedInput.mapLabels(tr(STR_MENU), tr(STR_OPEN), tr(STR_HOME_PAGE_PREVIOUS), tr(STR_HOME_PAGE_NEXT));
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    return;
  }
  // While editing, the arrows go through the layouts, which wrap around, and the middle
  // ends the edit; a drawing has only the middle.
  const int currentPage = stops.currentPageIndex();
  const int y = renderer.getScreenHeight() - 40;
  if (!drawing() && (editing() || currentPage > 0)) drawLucideIcon(renderer, icon_home_prev_24, kMargin + 2, y + 8);
  if (!drawing() && (editing() || currentPage < stops.pageCount() - 1)) {
    drawLucideIcon(renderer, icon_home_next_24, renderer.getScreenWidth() - kMargin - 26, y + 8);
  }
  char name[BookOrbitHomePages::kNameSize];
  if (editing() || drawing()) {
    snprintf(name, sizeof(name), "%s", tr(STR_DONE));
  } else {
    pageName(page, name, sizeof(name));
  }
  const int width = renderer.getTextWidth(UI_10_FONT_ID, name, EpdFontFamily::BOLD);
  renderer.drawText(UI_10_FONT_ID, (renderer.getScreenWidth() - width) / 2, y + 7, name, true, EpdFontFamily::BOLD);
}

void BookOrbitHomeUi::drawTitle(const int page) const {
  const BookOrbitHomeTiles tiles(renderer);
  const int pageCount = stops.pageCount();
  const int currentPage = stops.currentPageIndex();
  char title[64];
  if (drawing()) {
    customLayoutName(drawnLayout, title, sizeof(title));
    return tiles.drawTitleRow(title, "");
  }
  // While editing, the layout's number replaces the page dots: it shows where the layouts
  // wrap around.
  if (editing()) {
    const BookOrbitHomePages::Layout shown = pages[static_cast<size_t>(page)].layout;
    char name[BookOrbitHomePages::kNameSize];
    BookOrbitHomeText::formatLayoutName(config, shown, name, sizeof(name));
    snprintf(title, sizeof(title), tr(STR_HOME_LAYOUT_FORMAT), name);
    char counter[12];
    snprintf(counter, sizeof(counter), "%d / %d", BookOrbitHomePages::layoutPosition(config, shown) + 1,
             BookOrbitHomePages::layoutCount(config));
    return tiles.drawTitleRow(title, counter);
  }
  if (page > 0) {
    pageName(page, title, sizeof(title));
    return tiles.drawTitleRow(title, pageCount, currentPage);
  }
  const char* heading = model.hasToday ? greeting(model.today) : tr(STR_HOME);
  if (model.hasToday && model.snapshot && model.snapshot->displayName[0] != '\0') {
    snprintf(title, sizeof(title), "%s, %s", heading, model.snapshot->displayName);
  } else {
    snprintf(title, sizeof(title), "%s", heading);
  }
  tiles.drawTitleRow(title, pageCount, currentPage);
}

void BookOrbitHomeUi::paintPage(const int page) {
  renderer.clearScreen();
  drawTopBar();
  drawTitle(page);
  if (drawing()) {
    drawDraft();
  } else {
    const BookOrbitHomePageContext context = pageContext();
    const auto& shown = pages[static_cast<size_t>(page)];
    for (int slot = 0; slot < BookOrbitHomePages::slotCount(config, shown.layout); slot++) {
      const BookOrbitHomeWidget* widget = BookOrbitHomeWidgets::find(shown.widgets[slot]);
      if (widget != nullptr) {
        widget->draw(context, tileAt(page, slot));
      } else if (editing()) {
        drawEmptySlot(tileAt(page, slot));
      }
    }
  }
  drawNavigation(page);
}

// A slot left to fill: its size in cells and a plus, in a dotted frame.
void BookOrbitHomeUi::drawEmptySlot(const BookOrbitHomeTile& tile) const {
  const Rect& rect = tile.rect;
  drawDottedFrame(renderer, rect);
  char size[8];
  BookOrbitHomeText::formatTileSize(tile.columns, tile.rows, size, sizeof(size));
  constexpr const char* kPlus = "+";
  const int plusWidth = renderer.getTextWidth(UI_12_FONT_ID, kPlus, EpdFontFamily::BOLD);
  const int sizeWidth = renderer.getTextWidth(SMALL_FONT_ID, size);
  const int top = rect.y + (rect.height - 52) / 2;
  renderer.drawText(UI_12_FONT_ID, rect.x + (rect.width - plusWidth) / 2, top, kPlus, true, EpdFontFamily::BOLD);
  renderer.drawText(SMALL_FONT_ID, rect.x + (rect.width - sizeWidth) / 2, top + 32, size);
}

// The layout being drawn: a dotted frame for each cell no tile covers, then each tile's
// frame with its size in cells.
void BookOrbitHomeUi::drawDraft() const {
  for (int row = 0; row < BookOrbitHomePages::kRows; row++) {
    for (int column = 0; column < BookOrbitHomePages::kColumns; column++) {
      if (BookOrbitHomePages::tileAt(draft, column, row) < 0) {
        drawDottedFrame(renderer, BookOrbitHomeLayout::cell(layout, column, row));
      }
    }
  }
  const BookOrbitHomeTiles tiles(renderer);
  for (int i = 0; i < draft.count; i++) {
    const BookOrbitHomePages::Slot& tile = draft.slots[i];
    const Rect rect = BookOrbitHomeLayout::slotRect(layout, tile);
    tiles.drawTileFrame(rect);
    char size[8];
    BookOrbitHomeText::formatTileSize(tile.columns, tile.rows, size, sizeof(size));
    const int width = renderer.getTextWidth(UI_12_FONT_ID, size, EpdFontFamily::BOLD);
    renderer.drawText(UI_12_FONT_ID, rect.x + (rect.width - width) / 2, rect.y + (rect.height - 28) / 2, size, true,
                      EpdFontFamily::BOLD);
  }
}
