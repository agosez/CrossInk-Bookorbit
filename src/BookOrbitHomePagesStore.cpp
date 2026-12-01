#include "BookOrbitHomePagesStore.h"

#include <HalStorage.h>
#include <Logging.h>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <initializer_list>
#include <iterator>

namespace BookOrbitHomePages {
namespace {
constexpr char PATH[] = "/.crosspoint/bookorbit_home_pages.bin";
constexpr char TMP_PATH[] = "/.crosspoint/bookorbit_home_pages.tmp";
constexpr uint32_t MAGIC = 0x50484242;  // "BBHP"
constexpr uint16_t VERSION = 4;         // 4: named custom layouts
constexpr size_t HEADER_SIZE = 8;       // magic, version, payload size
// Template, flags, layout, a widget then a shelf per slot, the name.
constexpr size_t PAGE_SIZE = 3 + 2 * kMaxSlots + kNameSize;
constexpr size_t SHELVES_SIZE = sizeof(Config::shelves);
constexpr size_t SLOTS_SIZE = sizeof(CustomLayout::slots);
constexpr size_t LAYOUT_SIZE = 1 + SLOTS_SIZE + kNameSize;  // the tile count, the tiles, the name
constexpr size_t PAYLOAD_SIZE = 1 + kMaxPages * PAGE_SIZE + SHELVES_SIZE + kMaxCustomLayouts * LAYOUT_SIZE;
static_assert(sizeof(BookOrbitHomeShelfSource) == 67, "bookorbit_home_pages.bin holds 67-byte shelves");
static_assert(sizeof(Widget) == 1 && sizeof(Layout) == 1 && sizeof(Template) == 1, "a byte each");
static_assert(sizeof(Slot) == 4, "bookorbit_home_pages.bin holds 4-byte tiles");
static_assert(static_cast<int>(Layout::Count) <= kFirstCustomLayout, "the custom layouts' numbers stay free");

// Every layout's slots end to end, in Layout order; kLayouts says where each starts.
constexpr Slot kSlots[] = {
    // Home
    {0, 0, 4, 2},
    {0, 2, 2, 1},
    {2, 2, 2, 1},
    {0, 3, 2, 1},
    {2, 3, 2, 1},
    {0, 4, 4, 2},
    // Library
    {0, 0, 4, 2},
    {0, 2, 4, 2},
    {0, 4, 2, 1},
    {2, 4, 2, 1},
    {0, 5, 2, 1},
    {2, 5, 2, 1},
    // Stats
    {0, 0, 4, 2},
    {0, 2, 2, 1},
    {2, 2, 2, 1},
    {0, 3, 2, 1},
    {2, 3, 2, 1},
    {0, 4, 4, 1},
    {0, 5, 4, 1},
    // Reading
    {0, 0, 4, 2},
    {0, 2, 4, 1},
    {0, 3, 4, 2},
    {0, 5, 4, 1},
    // StatsWide
    {0, 0, 4, 2},
    {0, 2, 4, 1},
    {0, 3, 2, 1},
    {2, 3, 2, 1},
    {0, 4, 4, 1},
    {0, 5, 4, 1},
    // Mosaic
    {0, 0, 2, 2},
    {2, 0, 2, 2},
    {0, 2, 2, 2},
    {2, 2, 2, 2},
    {0, 4, 2, 2},
    {2, 4, 2, 2},
    // Dashboard
    {0, 0, 4, 2},
    {0, 2, 1, 1},
    {1, 2, 1, 1},
    {2, 2, 1, 1},
    {3, 2, 1, 1},
    {0, 3, 2, 1},
    {2, 3, 2, 1},
    {0, 4, 4, 2},
    // Magazine
    {0, 0, 4, 2},
    {0, 2, 2, 2},
    {2, 2, 1, 1},
    {3, 2, 1, 1},
    {2, 3, 1, 1},
    {3, 3, 1, 1},
    {0, 4, 1, 1},
    {1, 4, 1, 1},
    {2, 4, 2, 2},
    {0, 5, 1, 1},
    {1, 5, 1, 1},
    // Columns
    {0, 0, 2, 2},
    {2, 0, 2, 1},
    {2, 1, 2, 1},
    {0, 2, 2, 1},
    {2, 2, 2, 2},
    {0, 3, 2, 1},
    {0, 4, 4, 2},
    // Bands
    {0, 0, 4, 1},
    {0, 1, 4, 1},
    {0, 2, 4, 1},
    {0, 3, 4, 1},
    {0, 4, 4, 1},
    {0, 5, 4, 1},
    // Compact
    {0, 0, 4, 1},
    {0, 1, 2, 1},
    {2, 1, 2, 1},
    {0, 2, 1, 1},
    {1, 2, 1, 1},
    {2, 2, 1, 1},
    {3, 2, 1, 1},
    {0, 3, 2, 1},
    {2, 3, 2, 1},
    {0, 4, 1, 1},
    {1, 4, 1, 1},
    {2, 4, 1, 1},
    {3, 4, 1, 1},
    {0, 5, 4, 1},
};

struct LayoutSlots {
  uint8_t first;
  uint8_t count;
};
constexpr LayoutSlots kLayouts[] = {
    {0, 6}, {6, 6}, {12, 7}, {19, 4}, {23, 6}, {29, 6}, {35, 8}, {43, 11}, {54, 7}, {61, 6}, {67, 14},
};
static_assert(sizeof(kLayouts) / sizeof(kLayouts[0]) == static_cast<size_t>(Layout::Count), "a row per layout");
static_assert(kLayouts[static_cast<size_t>(Layout::Count) - 1].first +
                      kLayouts[static_cast<size_t>(Layout::Count) - 1].count ==
                  sizeof(kSlots) / sizeof(kSlots[0]),
              "kLayouts covers kSlots exactly");

constexpr int kBuiltInLayouts = static_cast<int>(Layout::Count);

Page makePage(const Layout layout, const std::initializer_list<Widget> widgets) {
  Page page;
  page.layout = layout;
  int i = 0;
  for (const Widget widget : widgets) page.widgets[i++] = widget;
  return page;
}

bool overlaps(const Slot& a, const Slot& b) {
  return a.column < b.column + b.columns && b.column < a.column + a.columns && a.row < b.row + b.rows &&
         b.row < a.row + a.rows;
}

bool before(const Slot& a, const Slot& b) { return a.row != b.row ? a.row < b.row : a.column < b.column; }

bool validTile(const Slot& tile) {
  const bool size = (tile.columns == 1 && tile.rows == 1) ||
                    ((tile.columns == 2 || tile.columns == 4) && (tile.rows == 1 || tile.rows == 2));
  return size && tile.column + tile.columns <= kColumns && tile.row + tile.rows <= kRows;
}

// Tiles of the right sizes, apart, in reading order.
bool validLayout(const CustomLayout& layout) {
  if (layout.count > kMaxSlots) return false;
  for (int i = 0; i < layout.count; i++) {
    const Slot& tile = layout.slots[i];
    if (!validTile(tile)) return false;
    if (i > 0 && !before(layout.slots[i - 1], tile)) return false;
    for (int j = 0; j < i; j++) {
      if (overlaps(layout.slots[j], tile)) return false;
    }
  }
  return true;
}

bool layoutExists(const Config& config, const Layout layout) { return slotCount(config, layout) > 0; }

bool validPage(const Config& config, const Page& page) {
  if (!layoutExists(config, page.layout)) return false;
  for (int slot = 0; slot < kMaxSlots; slot++) {
    if (page.widgets[slot] >= Widget::Count) return false;
    if (page.widgets[slot] == Widget::Shelf && page.shelves[slot] > kDefaultBottomShelf) return false;
  }
  return true;
}

// A newer firmware's template is an empty page's here; Home stays the first page's.
Template knownTemplate(const int page, const Template origin) {
  if (page == 0) return Template::Home;
  return origin != Template::Home && origin < Template::Count ? origin : Template::Empty;
}

void resetEntry(PageEntry& entry, const Template origin) {
  entry.origin = origin;
  entry.flags = 0;
  memset(entry.name, 0, sizeof(entry.name));
  entry.page = Page{};
}

// The name without the spaces around it, cut on a character boundary.
void copyName(char (&out)[kNameSize], const char* name) {
  memset(out, 0, sizeof(out));
  if (name == nullptr) return;
  while (*name == ' ') name++;
  size_t length = strnlen(name, sizeof(out) - 1);
  if (name[length] != '\0') {
    while (length > 0 && (static_cast<uint8_t>(name[length]) & 0xC0) == 0x80) length--;
  }
  while (length > 0 && name[length - 1] == ' ') length--;
  memcpy(out, name, length);
}

// A shelf from the card, cut to its strings. A newer firmware's kind lists nothing here.
bool validShelf(BookOrbitHomeShelfSource& shelf) {
  shelf.id[sizeof(shelf.id) - 1] = '\0';
  shelf.name[sizeof(shelf.name) - 1] = '\0';
  return static_cast<int>(shelf.kind) < BOOKORBIT_HOME_SHELF_KIND_COUNT;
}

void readPage(const uint8_t* bytes, PageEntry& entry) {
  entry.origin = static_cast<Template>(bytes[0]);
  entry.flags = bytes[1];
  entry.page.layout = static_cast<Layout>(bytes[2]);
  memcpy(entry.page.widgets, bytes + 3, kMaxSlots);
  memcpy(entry.page.shelves, bytes + 3 + kMaxSlots, kMaxSlots);
  memcpy(entry.name, bytes + 3 + 2 * kMaxSlots, kNameSize);
  entry.name[kNameSize - 1] = '\0';
}

void writePage(const PageEntry& entry, uint8_t* bytes) {
  bytes[0] = static_cast<uint8_t>(entry.origin);
  bytes[1] = entry.flags;
  bytes[2] = static_cast<uint8_t>(entry.page.layout);
  memcpy(bytes + 3, entry.page.widgets, kMaxSlots);
  memcpy(bytes + 3 + kMaxSlots, entry.page.shelves, kMaxSlots);
  memcpy(bytes + 3 + 2 * kMaxSlots, entry.name, kNameSize);
}

// Everything past the header, straight into place but for the pages.
bool readPayload(HalFile& file, Config& out) {
  uint8_t count = 0;
  if (file.read(&count, 1) != 1 || count < 1 || count > kMaxPages) return false;
  out.pageCount = count;
  uint8_t bytes[PAGE_SIZE];
  for (PageEntry& entry : out.pages) {
    if (file.read(bytes, sizeof(bytes)) != static_cast<int>(sizeof(bytes))) return false;
    readPage(bytes, entry);
  }
  if (file.read(reinterpret_cast<uint8_t*>(out.shelves), SHELVES_SIZE) != static_cast<int>(SHELVES_SIZE)) return false;
  for (CustomLayout& layout : out.layouts) {
    if (file.read(&layout.count, 1) != 1) return false;
    if (file.read(reinterpret_cast<uint8_t*>(layout.slots), SLOTS_SIZE) != static_cast<int>(SLOTS_SIZE)) return false;
    if (file.read(reinterpret_cast<uint8_t*>(layout.name), kNameSize) != kNameSize) return false;
    layout.name[kNameSize - 1] = '\0';
  }
  return true;
}

// What a newer firmware saved that this one cannot show goes back to its default: a
// layout drawn wrong is freed, and a page naming an unknown layout, widget or shelf is
// its template's again.
void dropUnknown(Config& config) {
  for (int i = 0; i < kMaxCustomLayouts; i++) {
    const CustomLayout& layout = config.layouts[i];
    if (layout.count == 0) {
      freeLayout(config, i);
    } else if (!validLayout(layout)) {
      LOG_ERR("HOME", "Freeing unreadable custom layout %d", i + 1);
      freeLayout(config, i);
    }
  }
  bool shelvesValid[kMaxShelves];
  for (int i = 0; i < kMaxShelves; i++) shelvesValid[i] = validShelf(config.shelves[i]);
  for (int i = 0; i < kMaxPages; i++) {
    PageEntry& entry = config.pages[i];
    if (i >= config.pageCount) {
      resetEntry(entry, Template::Empty);
      continue;
    }
    entry.origin = knownTemplate(i, entry.origin);
    entry.flags &= PAGE_CUSTOM;
    if ((entry.flags & PAGE_CUSTOM) == 0) {
      entry.page = Page{};
      continue;
    }
    bool shelvesKnown = true;
    for (int slot = 0; slot < kMaxSlots; slot++) {
      const uint8_t shelf = entry.page.shelves[slot];
      if (entry.page.widgets[slot] == Widget::Shelf && shelf < kMaxShelves) {
        shelvesKnown = shelvesKnown && shelvesValid[shelf];
      }
    }
    if (!validPage(config, entry.page) || !shelvesKnown) {
      LOG_ERR("HOME", "Home page %d names an unknown layout, widget or shelf", i + 1);
      entry.flags = 0;
      entry.page = Page{};
    }
  }
}
}  // namespace

// In place: GCC's ESP32 toolchains fail to compile the assignment of a Config{}
// temporary, which would also take 1 KB of stack.
void clear(Config& config) {
  config.pageCount = 3;
  constexpr Template kDefaults[kMaxPages] = {Template::Home, Template::Library, Template::Stats, Template::Empty,
                                             Template::Empty};
  for (int i = 0; i < kMaxPages; i++) resetEntry(config.pages[i], kDefaults[i]);
  std::fill(std::begin(config.shelves), std::end(config.shelves), BookOrbitHomeShelfSource{});
  for (int i = 0; i < kMaxCustomLayouts; i++) freeLayout(config, i);
}

Layout customLayout(const int index) { return static_cast<Layout>(kFirstCustomLayout + index); }

int customLayoutIndex(const Layout layout) {
  const int index = static_cast<int>(layout) - kFirstCustomLayout;
  return index >= 0 && index < kMaxCustomLayouts ? index : -1;
}

int slotCount(const Config& config, const Layout layout) {
  if (layout < Layout::Count) return kLayouts[static_cast<size_t>(layout)].count;
  const int custom = customLayoutIndex(layout);
  return custom >= 0 ? config.layouts[custom].count : 0;
}

Slot slotAt(const Config& config, const Layout layout, const int index) {
  if (index < 0 || index >= slotCount(config, layout)) return Slot{0, 0, 0, 0};
  if (layout < Layout::Count) return kSlots[kLayouts[static_cast<size_t>(layout)].first + index];
  return config.layouts[customLayoutIndex(layout)].slots[index];
}

int layoutCount(const Config& config) {
  return kBuiltInLayouts + static_cast<int>(std::count_if(std::begin(config.layouts), std::end(config.layouts),
                                                          [](const CustomLayout& layout) { return layout.count > 0; }));
}

int layoutPosition(const Config& config, const Layout layout) {
  if (layout < Layout::Count) return static_cast<int>(layout);
  const int custom = customLayoutIndex(layout);
  if (custom < 0 || config.layouts[custom].count == 0) return 0;
  return kBuiltInLayouts + static_cast<int>(std::count_if(std::begin(config.layouts), config.layouts + custom,
                                                          [](const CustomLayout& other) { return other.count > 0; }));
}

Layout layoutAtPosition(const Config& config, const int position) {
  const int count = layoutCount(config);
  int wrapped = (position % count + count) % count;
  if (wrapped < kBuiltInLayouts) return static_cast<Layout>(wrapped);
  wrapped -= kBuiltInLayouts;
  for (int i = 0; i < kMaxCustomLayouts; i++) {
    if (config.layouts[i].count > 0 && wrapped-- == 0) return customLayout(i);
  }
  return Layout::Home;
}

bool layoutInUse(const Config& config, const int index) {
  const Layout layout = customLayout(index);
  return std::any_of(config.pages, config.pages + config.pageCount, [layout](const PageEntry& entry) {
    return (entry.flags & PAGE_CUSTOM) != 0 && entry.page.layout == layout;
  });
}

void renameLayout(Config& config, const int index, const char* name) {
  if (index >= 0 && index < kMaxCustomLayouts) copyName(config.layouts[index].name, name);
}

void freeLayout(Config& config, const int index) {
  if (index < 0 || index >= kMaxCustomLayouts) return;
  CustomLayout& layout = config.layouts[index];
  layout.count = 0;
  std::fill(std::begin(layout.slots), std::end(layout.slots), Slot{0, 0, 0, 0});
  memset(layout.name, 0, sizeof(layout.name));
}

int tileAt(const CustomLayout& layout, const int column, const int row) {
  const Slot cell{static_cast<uint8_t>(column), static_cast<uint8_t>(row), 1, 1};
  const Slot* end = layout.slots + layout.count;
  const Slot* tile = std::find_if(layout.slots, end, [&cell](const Slot& slot) { return overlaps(slot, cell); });
  return tile != end ? static_cast<int>(tile - layout.slots) : -1;
}

Slot tileFor(const int column, const int row, const int columns, const int rows) {
  const int left = std::min(column, kColumns - columns);
  const int top = std::min(row, kRows - rows);
  return Slot{static_cast<uint8_t>(std::clamp(left, 0, kColumns - 1)), static_cast<uint8_t>(std::max(top, 0)),
              static_cast<uint8_t>(columns), static_cast<uint8_t>(rows)};
}

bool placeTile(CustomLayout& layout, const Slot& tile) {
  if (!validTile(tile)) return false;
  const auto covered = [&tile](const Slot& slot) { return overlaps(slot, tile); };
  Slot* const end = layout.slots + layout.count;
  if (layout.count - std::count_if(layout.slots, end, covered) >= kMaxSlots) return false;
  // What stays keeps its reading order; the new tile goes where it reads.
  Slot* const kept = std::remove_if(layout.slots, end, covered);
  Slot* const at = std::upper_bound(layout.slots, kept, tile, before);
  std::copy_backward(at, kept, kept + 1);
  *at = tile;
  layout.count = static_cast<uint8_t>(kept - layout.slots + 1);
  std::fill(layout.slots + layout.count, std::end(layout.slots), Slot{0, 0, 0, 0});
  return true;
}

void removeTile(CustomLayout& layout, const int index) {
  if (index < 0 || index >= layout.count) return;
  std::copy(layout.slots + index + 1, layout.slots + layout.count, layout.slots + index);
  layout.slots[--layout.count] = Slot{0, 0, 0, 0};
}

Page defaultPage(const Template origin, const DefaultInputs& inputs) {
  using W = Widget;
  switch (origin) {
    case Template::Home:
      if (inputs.stats)
        return makePage(Layout::Home, {W::CurrentBook, W::Streak, W::Week, W::Goal, W::BookOrbit, W::AlsoReading});
      return makePage(Layout::Reading, {W::CurrentBook, W::BookOrbit, W::AlsoReading, W::Card});
    case Template::Library: {
      Page library = makePage(Layout::Library, {W::Shelf, W::Shelf, W::Catalog, W::Authors, W::Series, W::Card});
      library.shelves[0] = kDefaultTopShelf;
      library.shelves[1] = kDefaultBottomShelf;
      return library;
    }
    case Template::Stats: {
      // The server's highlight of the day, or this device's reading habits without one.
      const W last = inputs.highlight ? W::Highlight : W::Activity;
      if (inputs.badge) {
        return makePage(Layout::Stats, {W::Year, W::Forecast, W::Badge, W::TimeOfDay, W::Weekdays, W::Records, last});
      }
      return makePage(Layout::StatsWide, {W::Year, W::Forecast, W::TimeOfDay, W::Weekdays, W::Records, last});
    }
    case Template::Empty:
    case Template::Count:
      break;
  }
  return makePage(Layout::Mosaic, {});
}

Page shownPage(const Config& config, const int page, const DefaultInputs& inputs) {
  if (page < 0 || page >= config.pageCount) return defaultPage(page == 0 ? Template::Home : Template::Empty, inputs);
  const PageEntry& entry = config.pages[page];
  if ((entry.flags & PAGE_CUSTOM) != 0) return entry.page;
  return defaultPage(entry.origin, inputs);
}

bool insertPage(Config& config, const int index, const Template origin, const char* name) {
  if (config.pageCount >= kMaxPages || index < 1 || index > config.pageCount) return false;
  if (origin == Template::Home || origin >= Template::Count) return false;
  std::copy_backward(config.pages + index, config.pages + config.pageCount, config.pages + config.pageCount + 1);
  resetEntry(config.pages[index], origin);
  copyName(config.pages[index].name, name);
  config.pageCount++;
  return true;
}

void renamePage(Config& config, const int page, const char* name) {
  if (page > 0 && page < config.pageCount && page < kMaxPages) copyName(config.pages[page].name, name);
}

bool removePage(Config& config, const int page) {
  if (page < 1 || page >= config.pageCount || page >= kMaxPages) return false;
  std::copy(config.pages + page + 1, config.pages + config.pageCount, config.pages + page);
  resetEntry(config.pages[--config.pageCount], Template::Empty);
  return true;
}

bool movePage(Config& config, const int from, const int to) {
  if (from < 1 || to < 1 || from >= config.pageCount || to >= config.pageCount || from == to) return false;
  // Swapped along, one neighbour at a time: the pages it passes shift back by one.
  const int step = from < to ? 1 : -1;
  for (int page = from; page != to; page += step) std::swap(config.pages[page], config.pages[page + step]);
  return true;
}

bool isDefault(const Config& config) {
  constexpr Template kDefaults[] = {Template::Home, Template::Library, Template::Stats};
  if (static_cast<size_t>(config.pageCount) != std::size(kDefaults)) return false;
  for (int i = 0; i < config.pageCount; i++) {
    const PageEntry& entry = config.pages[i];
    if (entry.origin != kDefaults[i] || entry.flags != 0 || entry.name[0] != '\0') return false;
  }
  return std::none_of(std::begin(config.layouts), std::end(config.layouts),
                      [](const CustomLayout& layout) { return layout.count > 0; });
}

bool sameName(const char* a, const char* b) {
  if (a == nullptr || b == nullptr) return a == b;
  const auto lower = [](const char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
  for (; *a != '\0' && *b != '\0'; a++, b++) {
    if (lower(*a) != lower(*b)) return false;
  }
  return *a == *b;
}

bool load(Config& out) {
  clear(out);
  if (!Storage.exists(PATH)) return false;
  HalFile file;
  if (!Storage.openFileForRead("HOME", PATH, file)) {
    LOG_ERR("HOME", "Cannot open the Home pages");
    return false;
  }
  uint8_t header[HEADER_SIZE];
  const int read = file.read(header, sizeof(header));
  uint32_t magic = 0;
  uint16_t version = 0;
  uint16_t size = 0;
  if (read == static_cast<int>(sizeof(header))) {
    memcpy(&magic, header, sizeof(magic));
    memcpy(&version, header + 4, sizeof(version));
    memcpy(&size, header + 6, sizeof(size));
  }
  const bool readable = magic == MAGIC && version == VERSION && size == PAYLOAD_SIZE && readPayload(file, out);
  file.close();
  if (!readable) {
    LOG_ERR("HOME", "Ignoring unreadable Home pages (read=%d version=%u)", read, static_cast<unsigned>(version));
    clear(out);
    return false;
  }
  dropUnknown(out);
  return true;
}

bool save(const Config& config) {
  HalFile file;
  if (!Storage.openFileForWrite("HOME", TMP_PATH, file)) {
    LOG_ERR("HOME", "Cannot write the Home pages");
    return false;
  }
  uint8_t bytes[PAGE_SIZE] = {};
  const uint16_t size = PAYLOAD_SIZE;
  memcpy(bytes, &MAGIC, sizeof(MAGIC));
  memcpy(bytes + 4, &VERSION, sizeof(VERSION));
  memcpy(bytes + 6, &size, sizeof(size));
  bytes[HEADER_SIZE] = config.pageCount;
  bool written = file.write(bytes, HEADER_SIZE + 1) == HEADER_SIZE + 1;
  for (const PageEntry& entry : config.pages) {
    writePage(entry, bytes);
    written = written && file.write(bytes, PAGE_SIZE) == PAGE_SIZE;
  }
  written = written && file.write(reinterpret_cast<const uint8_t*>(config.shelves), SHELVES_SIZE) == SHELVES_SIZE;
  for (const CustomLayout& layout : config.layouts) {
    written = written && file.write(&layout.count, 1) == 1 &&
              file.write(reinterpret_cast<const uint8_t*>(layout.slots), SLOTS_SIZE) == SLOTS_SIZE &&
              file.write(reinterpret_cast<const uint8_t*>(layout.name), kNameSize) == kNameSize;
  }
  file.close();
  if (!written) {
    LOG_ERR("HOME", "Cannot write the Home pages");
    Storage.remove(TMP_PATH);
    return false;
  }
  Storage.remove(PATH);
  if (!Storage.rename(TMP_PATH, PATH)) {
    LOG_ERR("HOME", "Cannot publish the Home pages");
    return false;
  }
  return true;
}

}  // namespace BookOrbitHomePages
