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
constexpr uint16_t VERSION = 1;
constexpr size_t HEADER_SIZE = 8;            // magic, version, payload size
constexpr size_t PAGE_SIZE = 2 + kMaxSlots;  // flags, layout, a widget per slot
constexpr size_t PAYLOAD_SIZE = kPageCount * PAGE_SIZE;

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

Page makePage(const Layout layout, const std::initializer_list<Widget> widgets) {
  Page page;
  page.layout = layout;
  int i = 0;
  for (const Widget widget : widgets) page.widgets[i++] = widget;
  return page;
}

bool validPage(const Page& page) {
  return page.layout < Layout::Count && std::all_of(
                                            std::begin(page.widgets), std::end(page.widgets),
                                            [](const Widget widget) { return widget < Widget::Count; });
}
}  // namespace

int slotCount(const Layout layout) { return layout < Layout::Count ? kLayouts[static_cast<size_t>(layout)].count : 0; }

Slot slotAt(const Layout layout, const int index) {
  if (index < 0 || index >= slotCount(layout)) return Slot{0, 0, 0, 0};
  return kSlots[kLayouts[static_cast<size_t>(layout)].first + index];
}

Page defaultPage(const int page, const DefaultInputs& inputs) {
  using W = Widget;
  switch (page) {
    case 0:
      if (inputs.stats)
        return makePage(Layout::Home, {W::CurrentBook, W::Streak, W::Week, W::Goal, W::BookOrbit, W::AlsoReading});
      return makePage(Layout::Reading, {W::CurrentBook, W::BookOrbit, W::AlsoReading, W::Card});
    case 1:
      return makePage(Layout::Library, {W::Shelf1, W::Shelf2, W::Catalog, W::Authors, W::Series, W::Card});
    default: {
      // The server's highlight of the day, or this device's reading habits without one.
      const W last = inputs.highlight ? W::Highlight : W::Activity;
      if (inputs.badge) {
        return makePage(Layout::Stats, {W::Year, W::Forecast, W::Badge, W::TimeOfDay, W::Weekdays, W::Records, last});
      }
      return makePage(Layout::StatsWide, {W::Year, W::Forecast, W::TimeOfDay, W::Weekdays, W::Records, last});
    }
  }
}

Page shownPage(const Config& config, const int page, const DefaultInputs& inputs) {
  if (page >= 0 && page < kPageCount && (config.flags[page] & PAGE_CUSTOM) != 0) return config.pages[page];
  return defaultPage(page, inputs);
}

bool load(Config& out) {
  out = Config{};
  if (!Storage.exists(PATH)) return false;
  HalFile file;
  if (!Storage.openFileForRead("HOME", PATH, file)) {
    LOG_ERR("HOME", "Cannot open the Home pages");
    return false;
  }
  uint8_t bytes[HEADER_SIZE + PAYLOAD_SIZE];
  const int read = file.read(bytes, sizeof(bytes));
  file.close();
  uint32_t magic = 0;
  uint16_t version = 0;
  uint16_t size = 0;
  if (read == static_cast<int>(sizeof(bytes))) {
    memcpy(&magic, bytes, sizeof(magic));
    memcpy(&version, bytes + 4, sizeof(version));
    memcpy(&size, bytes + 6, sizeof(size));
  }
  if (magic != MAGIC || version != VERSION || size != PAYLOAD_SIZE) {
    LOG_ERR("HOME", "Ignoring unreadable Home pages (read=%d version=%u)", read, static_cast<unsigned>(version));
    return false;
  }

  const uint8_t* cursor = bytes + HEADER_SIZE;
  for (int i = 0; i < kPageCount; i++, cursor += PAGE_SIZE) {
    Page page;
    page.layout = static_cast<Layout>(cursor[1]);
    for (int slot = 0; slot < kMaxSlots; slot++) page.widgets[slot] = static_cast<Widget>(cursor[2 + slot]);
    if (!validPage(page)) {
      // A newer firmware's layout or widget: this one keeps the page's default.
      LOG_ERR("HOME", "Home page %d names an unknown layout or widget", i);
      continue;
    }
    out.flags[i] = cursor[0];
    out.pages[i] = page;
  }
  return true;
}

bool save(const Config& config) {
  uint8_t bytes[HEADER_SIZE + PAYLOAD_SIZE] = {};
  const uint16_t size = PAYLOAD_SIZE;
  memcpy(bytes, &MAGIC, sizeof(MAGIC));
  memcpy(bytes + 4, &VERSION, sizeof(VERSION));
  memcpy(bytes + 6, &size, sizeof(size));
  uint8_t* cursor = bytes + HEADER_SIZE;
  for (int i = 0; i < kPageCount; i++, cursor += PAGE_SIZE) {
    cursor[0] = config.flags[i];
    cursor[1] = static_cast<uint8_t>(config.pages[i].layout);
    for (int slot = 0; slot < kMaxSlots; slot++) cursor[2 + slot] = static_cast<uint8_t>(config.pages[i].widgets[slot]);
  }

  HalFile file;
  if (!Storage.openFileForWrite("HOME", TMP_PATH, file)) {
    LOG_ERR("HOME", "Cannot write the Home pages");
    return false;
  }
  const bool written = file.write(bytes, sizeof(bytes)) == sizeof(bytes);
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
