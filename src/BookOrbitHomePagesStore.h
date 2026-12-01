#pragma once

#include <BookOrbitHomeShelfSource.h>

#include <cstdint>

/**
 * The BookOrbit Home's pages: one to five, Home first, each one of the layouts of its
 * grid of 4 columns by 6 rows with a widget in each of the layout's slots. Up to five
 * layouts drawn on the device join the built-in ones.
 *
 * A page nobody customised follows its template's screen (defaultPage()), which adapts
 * to the reading stats setting and to what the snapshot holds. Saved in
 * /.crosspoint/bookorbit_home_pages.bin (docs/file-formats.md). Cells and slots only:
 * pixels are BookOrbitHomeLayout's, so the syncs can read this without the UI.
 */
namespace BookOrbitHomePages {

constexpr int kColumns = 4;
constexpr int kRows = 6;
constexpr int kMaxPages = 5;
constexpr int kMaxSlots = 16;
// The different shelves the pages list together: the syncs fetch each of them.
constexpr int kMaxShelves = 6;
constexpr int kMaxCustomLayouts = 5;
constexpr int kNameSize = 24;  // a page's or a layout's name in UTF-8, its terminator included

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
  Shelf = 14,  // lists the slot's source (Page::shelves)
  Catalog = 15,
  Authors = 16,
  Series = 17,
  Card = 18,
  BookOrbit = 19,
  Count
};

// Saved by number: append only. The custom layouts take the numbers from
// kFirstCustomLayout on.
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
constexpr uint8_t kFirstCustomLayout = 0x80;

Layout customLayout(int index);
// Which of Config::layouts it is; -1 for a built-in layout.
int customLayoutIndex(Layout layout);

// What a page started as: its default screen, and what Reset brings back. Home is the
// first page's, and only its. Saved by number: append only.
enum class Template : uint8_t { Home = 0, Library = 1, Stats = 2, Empty = 3, Count };

// A rectangle of cells inside the grid, starting on any column it fits from.
struct Slot {
  uint8_t column;
  uint8_t row;
  uint8_t columns;
  uint8_t rows;
};

// A layout drawn on the device: its tiles in reading order, top to bottom, then left to
// right. Cells can stay empty. No tile leaves it free, and nameless.
struct CustomLayout {
  uint8_t count = 0;
  Slot slots[kMaxSlots] = {};
  char name[kNameSize] = {};  // empty: "Custom" and its number, in the device's language
};

// A Shelf slot's source: one of Config::shelves, or the BookOrbit settings' top and
// bottom shelves, which the Library page lists by default.
constexpr uint8_t kDefaultTopShelf = kMaxShelves;
constexpr uint8_t kDefaultBottomShelf = kMaxShelves + 1;

struct Page {
  Layout layout = Layout::Home;
  Widget widgets[kMaxSlots] = {};
  uint8_t shelves[kMaxSlots] = {};  // per Shelf slot, the source it lists
};

constexpr uint8_t PAGE_CUSTOM = 1;  // the saved page replaces the template's

struct PageEntry {
  Template origin = Template::Empty;
  uint8_t flags = 0;
  char name[kNameSize] = {};  // empty: the template's own name
  Page page;                  // what the page shows once PAGE_CUSTOM
};

// About 1 KB. Starts as the default three pages, as clear() leaves it.
struct Config {
  Config() {
    pages[0].origin = Template::Home;
    pages[1].origin = Template::Library;
    pages[2].origin = Template::Stats;
  }

  uint8_t pageCount = 3;
  PageEntry pages[kMaxPages];
  // The customised pages' shelves. An entry no saved Shelf slot names is free.
  BookOrbitHomeShelfSource shelves[kMaxShelves] = {};
  CustomLayout layouts[kMaxCustomLayouts] = {};
};

// Back to the default three pages, no layout drawn.
void clear(Config& config);

// A layout's slots, in reading order. None for an unknown layout or a free custom one.
int slotCount(const Config& config, Layout layout);
Slot slotAt(const Config& config, Layout layout, int index);

// The layouts the page editor goes through: the built-in ones, then the custom ones in
// use, by number. A position past either end wraps around.
int layoutCount(const Config& config);
int layoutPosition(const Config& config, Layout layout);
Layout layoutAtPosition(const Config& config, int position);
// Whether a page shows that custom layout.
bool layoutInUse(const Config& config, int index);
// The name is trimmed and cut as a page's is. Frees it of its tiles and its name.
void renameLayout(Config& config, int index, const char* name);
void freeLayout(Config& config, int index);

// The tile of a custom layout over that cell; -1 for none.
int tileAt(const CustomLayout& layout, int column, int row);
// A tile of that size from that cell: shifted left when it would pass the last column,
// and up when it would pass the last row.
Slot tileFor(int column, int row, int columns, int rows);
// Puts the tile in place of those it overlaps. False, leaving the layout as it was, when
// it would hold more than kMaxSlots tiles.
bool placeTile(CustomLayout& layout, const Slot& tile);
void removeTile(CustomLayout& layout, int index);

// What today's screens adapt to.
struct DefaultInputs {
  bool stats = true;       // reading stats tracked
  bool badge = false;      // the snapshot names a next badge
  bool highlight = false;  // the snapshot carries a highlight of the day
};

// The template's screen. An Empty page is a mosaic left to fill.
Page defaultPage(Template origin, const DefaultInputs& inputs);

// What the page shows: the saved one once customised, its template's otherwise.
Page shownPage(const Config& config, int page, const DefaultInputs& inputs);

// A new page at that index, after Home, not customised. False when there are already
// kMaxPages. The name loses the spaces around it and is cut to kNameSize - 1 bytes on
// a character boundary.
bool insertPage(Config& config, int index, Template origin, const char* name);
void renamePage(Config& config, int page, const char* name);
// Any page but Home.
bool removePage(Config& config, int page);
// Takes the page out and puts it back at that index, the pages between shifting by one.
// Home stays first.
bool movePage(Config& config, int from, int to);
// The default three pages, none renamed or customised, and no layout drawn.
bool isDefault(const Config& config);

// Whether two names read the same: ASCII letters match whatever their case.
bool sameName(const char* a, const char* b);

// Reads the saved pages. False without a file or with an unreadable one, which leaves
// the default three pages.
bool load(Config& out);
bool save(const Config& config);

}  // namespace BookOrbitHomePages
