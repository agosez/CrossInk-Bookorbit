#pragma once

#include <HalDisplay.h>

#include <array>
#include <cstdint>
#include <string>

#include "BookOrbitHomeLayout.h"
#include "BookOrbitHomeModel.h"
#include "BookOrbitHomePagesStore.h"
#include "BookOrbitHomeStops.h"
#include "components/themes/BaseTheme.h"

class GfxRenderer;
class MappedInputManager;
struct BookOrbitHomePageContext;
struct BookOrbitHomeTile;

// The BookOrbit theme's Home: pages of tiles over the firmware's own status bar.
//
// Everything on screen comes from the SD card (BookOrbitHomeModel), so opening Home never
// waits on the network. The stop table (BookOrbitHomeStops) is computed once in begin()
// and stays immutable while the render task reads it, which lets loop() move the
// selection without taking the render lock. Moving the selection only touches the ring
// in the white gutter around a tile (see render()): no redraw, no SD read and no extra
// buffer. Each page is a layout of the grid with a widget per slot (BookOrbitHomePages),
// and each widget draws itself in its tile (widgets/BookOrbitHomeWidget.h).
class BookOrbitHomeUi final {
 public:
  using Action = BookOrbitHomeStops::Action;
  using Page = BookOrbitHomeStops::Page;
  using Stop = BookOrbitHomeStops::Stop;
  using Source = BookOrbitHomeSource;

  static constexpr int MAX_BOOKS = BookOrbitHomeLayout::kMaxBooks;
  static constexpr int TAP_PREVIOUS_PAGE = 100;  // the previous layout while editing
  static constexpr int TAP_NEXT_PAGE = 101;      // the next layout while editing
  static constexpr int TAP_DONE = 102;           // ends the edit

  BookOrbitHomeUi(GfxRenderer& renderer, const MappedInputManager& mappedInput);

  // Reads what the pages show and lays them out. Call again when that data changed;
  // the next render() repaints the page.
  void begin(const Source& source);

  // Paints the current page, or only moves the ring when that is all that changed.
  void render(HalDisplay::RefreshMode refreshMode);

  // Moves through the current page's tiles, wrapping at either end.
  void moveSelection(const int delta) { stops.moveSelection(delta); }
  void movePage(const int delta) { stops.movePage(delta); }
  // Null when the page has no stop to activate.
  const Stop* selectedStop() const { return stops.selectedStop(); }
  const Stop* stopAt(const int index) const { return stops.stopAt(index); }
  // The server book behind an OpenCatalogBook stop.
  const BookOrbitHomeBook* catalogBook(const int arg) const { return model.catalogBook(arg); }

  // The covers the shown pages draw, and at which sizes. Rescaling a dithered 1-bit image
  // aliases badly, so thumbnails are generated at each of them.
  BookOrbitHomeStore::CoverPlan coverPlan() const;

  // The menu's Customize, for the page on screen. Like begin(), the calls below rewrite
  // what the render task reads, so they run under the render lock. Those that save the
  // pages leave the caller to call begin() again.
  Page pageOnScreen() const { return stops.pageAt(stops.currentPageIndex()); }
  bool pageCustomised() const;
  bool canHidePage() const { return pageOnScreen() != Page::Home; }
  bool hasHiddenPages() const;
  void resetPage();
  void hidePage();
  void showHiddenPages();

  // Edits the page on screen in place: its slots become the stops and the layouts take
  // turns. The widgets keep their reading order whatever the layout, so coming back to a
  // layout before finishing finds the page as it was.
  bool editing() const { return editedPage >= 0; }
  void startEditing();
  void changeLayout(int delta);
  BookOrbitHomePages::Widget slotWidget(int slot) const;
  void setSlotWidget(int slot, BookOrbitHomePages::Widget widget);
  // Saves the page when the edit changed it, and says so.
  bool finishEditing();

  // Empty when the book has no cover file to draw.
  static std::string coverPath(const RecentBook& book, int width, int height);

 private:
  BookOrbitHomePageContext pageContext() const;
  bool pageShown(Page page) const;
  BookOrbitHomeTile tileAt(Page page, int slot) const;
  void addPageStops(const BookOrbitHomePageContext& context, Page page);
  void buildStops();
  void savePages();
  void drawEmptySlot(const BookOrbitHomeTile& tile) const;
  void drawTitle(Page page) const;
  void paintPage(Page page);
  void drawTopBar() const;
  void drawNavigation(Page page) const;
  void drawRing(int stopIndex, bool state) const;
  void registerTouchTargets() const;
  uint32_t framebufferHash() const;

  GfxRenderer& renderer;
  const MappedInputManager& mappedInput;
  BookOrbitHomeModel model;
  BookOrbitHomeLayout::Grid layout;
  BookOrbitHomeStops stops;
  // The pages as saved, read in begin(), and what each page shows: the saved pages or
  // today's screens.
  BookOrbitHomePages::Config config;
  std::array<BookOrbitHomePages::Page, BookOrbitHomePages::kPageCount> pages{};
  bool showRing = false;

  // The page being edited, -1 for none; its widgets in reading order, those past the
  // layout's slots included; the page as it was.
  int editedPage = -1;
  std::array<BookOrbitHomePages::Widget, BookOrbitHomePages::kMaxSlots> editedWidgets{};
  BookOrbitHomePages::Page pageBeforeEdit;

  // What the framebuffer holds, owned by the render task.
  bool painted = false;
  bool repaintRequested = true;
  int paintedPage = -1;
  int paintedStop = -1;
  uint32_t paintedHash = 0;
  int pageTurnsSinceHalfRefresh = 0;
};
