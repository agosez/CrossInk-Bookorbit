#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

struct Rect;

// The BookOrbit Home's pages and the stops on them: what the buttons walk through and a
// tap lands on. The table is built in begin() and stays immutable while the render task
// reads it, which lets loop() move the selection without taking the render lock.
class BookOrbitHomeStops {
 public:
  enum class Action : uint8_t {
    None,
    OpenBook,         // arg: index into the recent books
    OpenCatalogBook,  // arg: see BookOrbitHomeModel::catalogBook()
    OpenLibrary,
    OpenStats,
    OpenSavedItems,
    OpenCatalog,
    OpenAuthors,
    OpenSeries,
    OpenContinueReading,  // the catalog's books in progress
    Refresh,
    EditSlot,  // arg: the slot of the page being customised
    EditCell,  // arg: the cell of the layout being drawn, row * 4 + column
  };
  // The saved pages' numbers run from 0, Home, to MAX_PAGES - 1.
  static constexpr int MAX_PAGES = 5;

  struct Stop {
    int16_t x = 0;
    int16_t y = 0;
    int16_t width = 0;
    int16_t height = 0;
    uint8_t radius = 0;
    uint8_t ringOutset = 0;  // 0 keeps the ring inside the rect, for rows inside a tile
    Action action = Action::None;
    uint8_t arg = 0;
  };

  // Empties the table and lists the pages shown, by number, Home always first. The
  // current page stays where it was when it still exists, on its first stop.
  void reset(const std::array<bool, MAX_PAGES>& shown);
  // The stops added from here on belong to that page. Every page is started in order,
  // shown or not, then MAX_PAGES closes the table.
  void startPage(int page);
  void add(const Rect& rect, int radius, int ringOutset, Action action, int arg = 0);

  int pageCount() const { return availablePages; }
  // The number of the page shown at that index.
  int pageAt(int index) const;
  // Shows that page, when it is among those shown.
  void showPage(int page);
  int pageFirstStopIndex(int pageIndex) const;
  int pageStopCount(int pageIndex) const;
  const Stop* stopAt(int index) const;

  int currentPageIndex() const { return currentPage; }
  // The table index of the selected stop on that page; -1 when the page has none there.
  int selectedStopIndex(int pageIndex) const;
  // Null when the page has no stop to activate.
  const Stop* selectedStop() const;
  // Moves through the current page's stops, wrapping at either end.
  void moveSelection(int delta);
  // Selects the current page's stop at that offset, or its last one.
  void select(int offset);
  void movePage(int delta);

 private:
  // No widget has more stops than grid cells, so a page holds at most 24: 1440 bytes for
  // five pages, on the heap with the rest of the BookOrbit Home while it is open.
  static constexpr int MAX_STOPS = MAX_PAGES * 24;

  std::array<Stop, MAX_STOPS> stops{};
  std::array<uint8_t, MAX_PAGES + 1> pageFirstStop{};
  std::array<uint8_t, MAX_PAGES> pages{};
  int stopCount = 0;
  int availablePages = 1;

  // Written by loop(), read by the render task, like HomeActivity::selectorIndex.
  int currentPage = 0;
  int selection = 0;
};
