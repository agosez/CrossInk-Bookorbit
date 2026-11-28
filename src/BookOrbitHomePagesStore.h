#pragma once

#include <cstdint>

/**
 * What each page of the BookOrbit Home shows: one of the predefined layouts of its grid
 * of 4 columns by 6 rows, and a widget in each of the layout's slots.
 *
 * A page nobody customised follows today's screens (defaultPage()), which adapt to the
 * reading stats setting and to what the snapshot holds. Saved in
 * /.crosspoint/bookorbit_home_pages.bin (docs/file-formats.md). Cells and slots only:
 * pixels are BookOrbitHomeLayout's, so the syncs can read this without the UI.
 */
namespace BookOrbitHomePages {

constexpr int kColumns = 4;
constexpr int kRows = 6;
constexpr int kPageCount = 3;  // Home, Library, Stats
constexpr int kMaxSlots = 16;

// Saved by number: append only.
enum class Widget : uint8_t {
  None = 0,
  CurrentBook = 1,
  AlsoReading = 2,
  Streak = 3,
  Week = 4,
  Goal = 5,
  Forecast = 6,
  Year = 7,
  TimeOfDay = 8,
  Weekdays = 9,
  Records = 10,
  Activity = 11,
  Highlight = 12,
  Badge = 13,
  Shelf1 = 14,
  Shelf2 = 15,
  Catalog = 16,
  Authors = 17,
  Series = 18,
  Card = 19,
  BookOrbit = 20,
  Count
};

// Saved by number: append only.
enum class Layout : uint8_t {
  Home = 0,       // today's Home page
  Library = 1,    // today's Library page
  Stats = 2,      // today's Stats page
  Reading = 3,    // the Home page without reading stats
  StatsWide = 4,  // the Stats page without a badge to earn
  Mosaic = 5,
  Dashboard = 6,
  Magazine = 7,
  Columns = 8,
  Bands = 9,
  Compact = 10,
  Count
};

// A rectangle of cells. Two columns wide starts on column 0 or 2; four wide on column 0.
struct Slot {
  uint8_t column;
  uint8_t row;
  uint8_t columns;
  uint8_t rows;
};

// A layout's slots, in reading order: top to bottom, then left to right.
int slotCount(Layout layout);
Slot slotAt(Layout layout, int index);

struct Page {
  Layout layout = Layout::Home;
  Widget widgets[kMaxSlots] = {};
};

constexpr uint8_t PAGE_CUSTOM = 1;  // the saved page replaces the default
constexpr uint8_t PAGE_HIDDEN = 2;  // Library or Stats left out, customised or not

struct Config {
  uint8_t flags[kPageCount] = {};
  Page pages[kPageCount];
};

// What today's screens adapt to.
struct DefaultInputs {
  bool stats = true;       // reading stats tracked
  bool badge = false;      // the snapshot names a next badge
  bool highlight = false;  // the snapshot carries a highlight of the day
};

// Today's screen for that page.
Page defaultPage(int page, const DefaultInputs& inputs);

// What the page shows: the saved one once customised, its default otherwise.
Page shownPage(const Config& config, int page, const DefaultInputs& inputs);

// Reads the saved pages. False without a file or with an unreadable one, which leaves
// every page to its default.
bool load(Config& out);
bool save(const Config& config);

}  // namespace BookOrbitHomePages
