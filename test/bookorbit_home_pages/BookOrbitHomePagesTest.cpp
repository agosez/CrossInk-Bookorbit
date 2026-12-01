#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <vector>

#include "BookOrbitHomePagesStore.h"
#include "HalStorage.h"

namespace pages = BookOrbitHomePages;
using pages::Layout;
using pages::Slot;
using pages::Template;
using pages::Widget;

namespace {
constexpr char kPath[] = "/.crosspoint/bookorbit_home_pages.bin";
constexpr size_t kHeader = 8;
constexpr size_t kPageRecord = 3 + 2 * pages::kMaxSlots + pages::kNameSize;
constexpr size_t kPagesStart = kHeader + 1;
constexpr size_t kShelvesStart = kPagesStart + pages::kMaxPages * kPageRecord;
constexpr size_t kLayoutsStart = kShelvesStart + pages::kMaxShelves * sizeof(BookOrbitHomeShelfSource);
constexpr size_t kLayoutRecord = 1 + 4 * pages::kMaxSlots + pages::kNameSize;
constexpr size_t kFileSize = kLayoutsStart + pages::kMaxCustomLayouts * kLayoutRecord;

bool allowedSize(const Slot& slot) {
  switch (slot.columns) {
    case 1:
      return slot.rows == 1;
    case 2:
    case 4:
      return slot.rows == 1 || slot.rows == 2;
    default:
      return false;
  }
}

int widgetCount(const pages::Page& page) {
  int count = 0;
  for (const Widget widget : page.widgets) count += widget != Widget::None;
  return count;
}

bool sameSlot(const Slot& a, const Slot& b) {
  return a.column == b.column && a.row == b.row && a.columns == b.columns && a.rows == b.rows;
}

class BookOrbitHomePagesTest : public ::testing::Test {
 protected:
  void SetUp() override { Storage.reset(); }
};
}  // namespace

TEST_F(BookOrbitHomePagesTest, EveryLayoutTilesTheGridExactly) {
  const pages::Config config;
  for (int l = 0; l < static_cast<int>(Layout::Count); l++) {
    const auto layout = static_cast<Layout>(l);
    const int count = pages::slotCount(config, layout);
    ASSERT_GT(count, 0) << "layout " << l;
    ASSERT_LE(count, pages::kMaxSlots) << "layout " << l;
    int covered[pages::kRows][pages::kColumns] = {};
    int previousRow = -1;
    int previousColumn = -1;
    for (int i = 0; i < count; i++) {
      const Slot slot = pages::slotAt(config, layout, i);
      EXPECT_TRUE(allowedSize(slot)) << "layout " << l << " slot " << i;
      ASSERT_LE(slot.column + slot.columns, pages::kColumns) << "layout " << l << " slot " << i;
      ASSERT_LE(slot.row + slot.rows, pages::kRows) << "layout " << l << " slot " << i;
      // Reading order: the buttons walk slots top to bottom, then left to right.
      EXPECT_TRUE(slot.row > previousRow || (slot.row == previousRow && slot.column > previousColumn))
          << "layout " << l << " slot " << i << " is out of reading order";
      previousRow = slot.row;
      previousColumn = slot.column;
      for (int r = slot.row; r < slot.row + slot.rows; r++) {
        for (int c = slot.column; c < slot.column + slot.columns; c++) covered[r][c]++;
      }
    }
    for (int r = 0; r < pages::kRows; r++) {
      for (int c = 0; c < pages::kColumns; c++) {
        EXPECT_EQ(covered[r][c], 1) << "layout " << l << " cell " << c << "," << r;
      }
    }
  }
}

TEST_F(BookOrbitHomePagesTest, OutOfRangeSlotsAreEmpty) {
  const pages::Config config;
  EXPECT_EQ(pages::slotAt(config, Layout::Home, -1).columns, 0);
  EXPECT_EQ(pages::slotAt(config, Layout::Home, pages::slotCount(config, Layout::Home)).columns, 0);
  EXPECT_EQ(pages::slotCount(config, Layout::Count), 0);
  // A free custom layout, and numbers past the custom ones.
  EXPECT_EQ(pages::slotCount(config, pages::customLayout(0)), 0);
  EXPECT_EQ(pages::slotCount(config, pages::customLayout(pages::kMaxCustomLayouts)), 0);
  EXPECT_EQ(pages::customLayoutIndex(Layout::Compact), -1);
  EXPECT_EQ(pages::customLayoutIndex(pages::customLayout(4)), 4);
}

TEST_F(BookOrbitHomePagesTest, DefaultsFillEverySlotOfTheirLayout) {
  const pages::Config config;
  for (const bool stats : {false, true}) {
    for (const bool badge : {false, true}) {
      for (const bool highlight : {false, true}) {
        const pages::DefaultInputs inputs{stats, badge, highlight};
        for (const Template origin : {Template::Home, Template::Library, Template::Stats}) {
          const pages::Page page = pages::defaultPage(origin, inputs);
          const int slots = pages::slotCount(config, page.layout);
          EXPECT_EQ(widgetCount(page), slots) << "template " << static_cast<int>(origin);
          for (int i = 0; i < slots; i++) EXPECT_NE(page.widgets[i], Widget::None);
        }
      }
    }
  }
}

TEST_F(BookOrbitHomePagesTest, DefaultsFollowTodaysScreens) {
  const pages::Page home = pages::defaultPage(Template::Home, {true, false, false});
  EXPECT_EQ(home.layout, Layout::Home);
  EXPECT_EQ(home.widgets[0], Widget::CurrentBook);
  EXPECT_EQ(home.widgets[5], Widget::AlsoReading);

  const pages::Page reading = pages::defaultPage(Template::Home, {false, false, false});
  EXPECT_EQ(reading.layout, Layout::Reading);
  EXPECT_EQ(reading.widgets[3], Widget::Card);

  // Library's shelves are the ones the BookOrbit settings chose.
  const pages::Page library = pages::defaultPage(Template::Library, {});
  EXPECT_EQ(library.layout, Layout::Library);
  EXPECT_EQ(library.widgets[0], Widget::Shelf);
  EXPECT_EQ(library.shelves[0], pages::kDefaultTopShelf);
  EXPECT_EQ(library.widgets[1], Widget::Shelf);
  EXPECT_EQ(library.shelves[1], pages::kDefaultBottomShelf);

  const pages::Page stats = pages::defaultPage(Template::Stats, {true, true, true});
  EXPECT_EQ(stats.layout, Layout::Stats);
  EXPECT_EQ(stats.widgets[2], Widget::Badge);
  EXPECT_EQ(stats.widgets[6], Widget::Highlight);

  const pages::Page plain = pages::defaultPage(Template::Stats, {true, false, false});
  EXPECT_EQ(plain.layout, Layout::StatsWide);
  EXPECT_EQ(plain.widgets[5], Widget::Activity);

  const pages::Page empty = pages::defaultPage(Template::Empty, {});
  EXPECT_EQ(empty.layout, Layout::Mosaic);
  EXPECT_EQ(widgetCount(empty), 0);
}

TEST_F(BookOrbitHomePagesTest, NoFileLeavesTheDefaultThreePages) {
  pages::Config config;
  config.pageCount = 5;
  config.pages[0].flags = pages::PAGE_CUSTOM;
  EXPECT_FALSE(pages::load(config));
  EXPECT_EQ(config.pageCount, 3);
  EXPECT_EQ(config.pages[0].origin, Template::Home);
  EXPECT_EQ(config.pages[1].origin, Template::Library);
  EXPECT_EQ(config.pages[2].origin, Template::Stats);
  for (const pages::PageEntry& entry : config.pages) EXPECT_EQ(entry.flags, 0);
  EXPECT_EQ(pages::shownPage(config, 0, {}).layout, Layout::Home);
  EXPECT_EQ(pages::shownPage(config, 1, {}).layout, Layout::Library);
}

TEST_F(BookOrbitHomePagesTest, SavedPagesComeBack) {
  pages::Config config;
  ASSERT_TRUE(pages::insertPage(config, 3, Template::Empty, "Weekend"));
  config.pages[1].flags = pages::PAGE_CUSTOM;
  pages::Page& library = config.pages[1].page;
  library.layout = Layout::Compact;
  for (int i = 0; i < pages::slotCount(config, Layout::Compact); i++) {
    library.widgets[i] = static_cast<Widget>(1 + i % (static_cast<int>(Widget::Count) - 1));
  }
  // Two shelves: a collection of the page's own, and the settings' bottom one.
  library.widgets[0] = Widget::Shelf;
  library.shelves[0] = 3;
  library.widgets[1] = Widget::Shelf;
  library.shelves[1] = pages::kDefaultBottomShelf;
  config.shelves[3].kind = BookOrbitHomeShelfKind::COLLECTION;
  std::strcpy(config.shelves[3].id, "c-12");
  std::strcpy(config.shelves[3].name, "Holidays");
  // The new page on a layout of its own.
  ASSERT_TRUE(pages::placeTile(config.layouts[2], Slot{0, 0, 4, 2}));
  ASSERT_TRUE(pages::placeTile(config.layouts[2], Slot{2, 3, 1, 1}));
  pages::renameLayout(config, 2, "Big and small");
  config.pages[3].flags = pages::PAGE_CUSTOM;
  config.pages[3].page.layout = pages::customLayout(2);
  config.pages[3].page.widgets[0] = Widget::CurrentBook;
  config.pages[3].page.widgets[1] = Widget::Streak;
  ASSERT_TRUE(pages::save(config));
  ASSERT_NE(Storage.bytes(kPath), nullptr);
  EXPECT_EQ(Storage.bytes(kPath)->size(), kFileSize);

  pages::Config loaded;
  ASSERT_TRUE(pages::load(loaded));
  ASSERT_EQ(loaded.pageCount, 4);
  EXPECT_EQ(loaded.pages[0].flags, 0);
  EXPECT_EQ(loaded.pages[1].flags, pages::PAGE_CUSTOM);
  EXPECT_EQ(loaded.pages[1].origin, Template::Library);
  const pages::Page shown = pages::shownPage(loaded, 1, {});
  EXPECT_EQ(shown.layout, Layout::Compact);
  EXPECT_EQ(std::memcmp(shown.widgets, library.widgets, sizeof(shown.widgets)), 0);
  EXPECT_EQ(std::memcmp(shown.shelves, library.shelves, sizeof(shown.shelves)), 0);
  EXPECT_TRUE(loaded.shelves[3].sameAs(config.shelves[3]));
  EXPECT_STREQ(loaded.shelves[3].name, "Holidays");

  EXPECT_EQ(loaded.pages[3].origin, Template::Empty);
  EXPECT_STREQ(loaded.pages[3].name, "Weekend");
  EXPECT_EQ(pages::shownPage(loaded, 3, {}).layout, pages::customLayout(2));
  ASSERT_EQ(pages::slotCount(loaded, pages::customLayout(2)), 2);
  EXPECT_TRUE(sameSlot(pages::slotAt(loaded, pages::customLayout(2), 1), Slot{2, 3, 1, 1}));
  EXPECT_TRUE(pages::layoutInUse(loaded, 2));
  EXPECT_STREQ(loaded.layouts[2].name, "Big and small");
  EXPECT_STREQ(loaded.layouts[0].name, "");
  // The other pages keep their defaults; Stats moved along to make room.
  EXPECT_EQ(pages::shownPage(loaded, 0, {}).layout, Layout::Home);
  EXPECT_EQ(loaded.pages[2].origin, Template::Stats);
}

TEST_F(BookOrbitHomePagesTest, UnknownWidgetsKeepThatPageToItsDefault) {
  pages::Config config;
  for (pages::PageEntry& entry : config.pages) {
    entry.flags = pages::PAGE_CUSTOM;
    entry.page.layout = Layout::Bands;
  }
  ASSERT_TRUE(pages::save(config));

  // A newer firmware's widget on the second page.
  std::vector<uint8_t> bytes = *Storage.bytes(kPath);
  bytes[kPagesStart + kPageRecord + 3] = static_cast<uint8_t>(Widget::Count);
  Storage.put(kPath, bytes);

  pages::Config loaded;
  ASSERT_TRUE(pages::load(loaded));
  EXPECT_EQ(loaded.pages[0].flags, pages::PAGE_CUSTOM);
  EXPECT_EQ(loaded.pages[1].flags, 0);
  EXPECT_EQ(loaded.pages[1].origin, Template::Library);
  EXPECT_EQ(loaded.pages[2].flags, pages::PAGE_CUSTOM);
}

TEST_F(BookOrbitHomePagesTest, UnknownShelvesKeepThatPageToItsDefault) {
  pages::Config config;
  for (pages::PageEntry& entry : config.pages) {
    entry.flags = pages::PAGE_CUSTOM;
    entry.page.layout = Layout::Bands;
    entry.page.widgets[0] = Widget::Shelf;
  }
  config.pages[0].page.shelves[0] = 2;
  config.pages[1].page.shelves[0] = pages::kDefaultBottomShelf + 1;  // past the settings' two
  config.pages[2].page.shelves[0] = 5;
  ASSERT_TRUE(pages::save(config));

  // A newer firmware's kind of shelf in the third page's entry.
  std::vector<uint8_t> bytes = *Storage.bytes(kPath);
  bytes[kShelvesStart + 5 * sizeof(BookOrbitHomeShelfSource)] = BOOKORBIT_HOME_SHELF_KIND_COUNT;
  Storage.put(kPath, bytes);

  pages::Config loaded;
  ASSERT_TRUE(pages::load(loaded));
  EXPECT_EQ(loaded.pages[0].flags, pages::PAGE_CUSTOM);
  EXPECT_EQ(loaded.pages[1].flags, 0);
  EXPECT_EQ(loaded.pages[2].flags, 0);
}

TEST_F(BookOrbitHomePagesTest, ALayoutDrawnWrongIsFreedWithItsPages) {
  pages::Config config;
  ASSERT_TRUE(pages::placeTile(config.layouts[0], Slot{0, 0, 2, 2}));
  ASSERT_TRUE(pages::placeTile(config.layouts[0], Slot{2, 0, 2, 2}));
  config.pages[1].flags = pages::PAGE_CUSTOM;
  config.pages[1].page.layout = pages::customLayout(0);
  ASSERT_TRUE(pages::save(config));

  // The second tile moved over the first.
  std::vector<uint8_t> bytes = *Storage.bytes(kPath);
  bytes[kLayoutsStart + 1 + 4] = 1;
  Storage.put(kPath, bytes);

  pages::Config loaded;
  ASSERT_TRUE(pages::load(loaded));
  EXPECT_EQ(pages::slotCount(loaded, pages::customLayout(0)), 0);
  EXPECT_EQ(loaded.pages[1].flags, 0);
  EXPECT_EQ(pages::shownPage(loaded, 1, {}).layout, Layout::Library);
}

TEST_F(BookOrbitHomePagesTest, UnknownTemplatesBecomeEmptyPages) {
  pages::Config config;
  ASSERT_TRUE(pages::insertPage(config, 3, Template::Empty, nullptr));
  ASSERT_TRUE(pages::save(config));
  std::vector<uint8_t> bytes = *Storage.bytes(kPath);
  bytes[kPagesStart] = static_cast<uint8_t>(Template::Library);  // Home stays first
  bytes[kPagesStart + 2 * kPageRecord] = static_cast<uint8_t>(Template::Home);
  bytes[kPagesStart + 3 * kPageRecord] = static_cast<uint8_t>(Template::Count);
  Storage.put(kPath, bytes);

  pages::Config loaded;
  ASSERT_TRUE(pages::load(loaded));
  EXPECT_EQ(loaded.pages[0].origin, Template::Home);
  EXPECT_EQ(loaded.pages[1].origin, Template::Library);
  EXPECT_EQ(loaded.pages[2].origin, Template::Empty);
  EXPECT_EQ(loaded.pages[3].origin, Template::Empty);
}

TEST_F(BookOrbitHomePagesTest, OtherVersionsAndPageCountsAreIgnored) {
  pages::Config config;
  config.pages[0].flags = pages::PAGE_CUSTOM;
  ASSERT_TRUE(pages::save(config));
  const std::vector<uint8_t> saved = *Storage.bytes(kPath);
  pages::Config loaded;

  std::vector<uint8_t> bytes = saved;
  bytes[4] = 2;  // three fixed pages
  Storage.put(kPath, bytes);
  EXPECT_FALSE(pages::load(loaded));
  EXPECT_EQ(loaded.pages[0].flags, 0);

  for (const uint8_t count : {0, pages::kMaxPages + 1}) {
    bytes = saved;
    bytes[kHeader] = count;
    Storage.put(kPath, bytes);
    EXPECT_FALSE(pages::load(loaded)) << "page count " << static_cast<int>(count);
    EXPECT_EQ(loaded.pageCount, 3);
  }

  Storage.put(kPath, std::vector<uint8_t>(saved.begin(), saved.begin() + 20));
  EXPECT_FALSE(pages::load(loaded));
}

TEST_F(BookOrbitHomePagesTest, PagesComeAndGoAfterHome) {
  pages::Config config;
  EXPECT_FALSE(pages::insertPage(config, 0, Template::Empty, "First"));  // Home stays first
  EXPECT_FALSE(pages::insertPage(config, 1, Template::Home, "Second home"));
  EXPECT_FALSE(pages::insertPage(config, 4, Template::Empty, "Past the end"));
  ASSERT_TRUE(pages::insertPage(config, 1, Template::Stats, "Numbers"));
  ASSERT_TRUE(pages::insertPage(config, 4, Template::Empty, "Last"));
  EXPECT_EQ(config.pageCount, pages::kMaxPages);
  EXPECT_FALSE(pages::insertPage(config, 2, Template::Empty, "Sixth"));
  EXPECT_EQ(config.pages[1].origin, Template::Stats);
  EXPECT_STREQ(config.pages[1].name, "Numbers");
  EXPECT_EQ(config.pages[2].origin, Template::Library);
  EXPECT_EQ(config.pages[3].origin, Template::Stats);
  EXPECT_STREQ(config.pages[4].name, "Last");

  EXPECT_FALSE(pages::removePage(config, 0));
  EXPECT_FALSE(pages::removePage(config, pages::kMaxPages));
  ASSERT_TRUE(pages::removePage(config, 2));
  EXPECT_EQ(config.pageCount, 4);
  EXPECT_EQ(config.pages[2].origin, Template::Stats);
  EXPECT_STREQ(config.pages[3].name, "Last");
  EXPECT_EQ(config.pages[4].origin, Template::Empty);
  EXPECT_STREQ(config.pages[4].name, "");

  pages::renamePage(config, 0, "Not Home");
  EXPECT_STREQ(config.pages[0].name, "");
  pages::renamePage(config, 1, "");
  EXPECT_STREQ(config.pages[1].name, "");
}

TEST_F(BookOrbitHomePagesTest, PagesMoveAfterHome) {
  pages::Config config;
  ASSERT_TRUE(pages::insertPage(config, 3, Template::Empty, "Weekend"));
  ASSERT_TRUE(pages::insertPage(config, 4, Template::Empty, "Notes"));
  const auto order = [&config] {
    std::vector<Template> out;
    for (int i = 0; i < config.pageCount; i++) out.push_back(config.pages[i].origin);
    return out;
  };
  // Right: the pages between shift left by one.
  ASSERT_TRUE(pages::movePage(config, 1, 3));
  EXPECT_EQ(order(), (std::vector<Template>{Template::Home, Template::Stats, Template::Empty, Template::Library,
                                            Template::Empty}));
  EXPECT_STREQ(config.pages[2].name, "Weekend");
  // Left, to the first place after Home.
  ASSERT_TRUE(pages::movePage(config, 4, 1));
  EXPECT_STREQ(config.pages[1].name, "Notes");
  EXPECT_EQ(config.pages[2].origin, Template::Stats);
  EXPECT_STREQ(config.pages[3].name, "Weekend");

  EXPECT_FALSE(pages::movePage(config, 0, 2));  // Home stays first
  EXPECT_FALSE(pages::movePage(config, 2, 0));
  EXPECT_FALSE(pages::movePage(config, 2, 5));  // past the last page
  EXPECT_FALSE(pages::movePage(config, 2, 2));
  EXPECT_EQ(config.pageCount, 5);
}

TEST_F(BookOrbitHomePagesTest, DefaultsAreTheThreePagesWithoutALayout) {
  pages::Config config;
  EXPECT_TRUE(pages::isDefault(config));
  pages::renamePage(config, 2, "Numbers");
  EXPECT_FALSE(pages::isDefault(config));
  pages::clear(config);
  EXPECT_TRUE(pages::isDefault(config));
  ASSERT_TRUE(pages::movePage(config, 1, 2));
  EXPECT_FALSE(pages::isDefault(config));
  pages::clear(config);
  ASSERT_TRUE(pages::placeTile(config.layouts[4], Slot{0, 0, 1, 1}));
  EXPECT_FALSE(pages::isDefault(config));
  pages::clear(config);
  config.pages[1].flags = pages::PAGE_CUSTOM;
  EXPECT_FALSE(pages::isDefault(config));
  pages::clear(config);
  ASSERT_TRUE(pages::removePage(config, 2));
  EXPECT_FALSE(pages::isDefault(config));
}

TEST_F(BookOrbitHomePagesTest, NamesLoseTheSpacesAroundThem) {
  pages::Config config;
  pages::renamePage(config, 1, "  Weekend reads ");
  EXPECT_STREQ(config.pages[1].name, "Weekend reads");
  pages::renamePage(config, 1, "   ");
  EXPECT_STREQ(config.pages[1].name, "");
  ASSERT_TRUE(pages::placeTile(config.layouts[0], Slot{0, 0, 4, 2}));
  pages::renameLayout(config, 0, " Bands ");
  EXPECT_STREQ(config.layouts[0].name, "Bands");
}

TEST_F(BookOrbitHomePagesTest, LongNamesAreCutOnACharacterBoundary) {
  pages::Config config;
  // 22 ASCII bytes, then a two-byte "é" that would end past the 23 kept.
  pages::renamePage(config, 1, "Lectures de la semaine\xC3\xA9");
  EXPECT_STREQ(config.pages[1].name, "Lectures de la semaine");
  pages::renamePage(config, 1, "Biblioth\xC3\xA8que");
  EXPECT_STREQ(config.pages[1].name, "Biblioth\xC3\xA8que");
}

TEST_F(BookOrbitHomePagesTest, AFreedLayoutLosesItsName) {
  pages::Config config;
  ASSERT_TRUE(pages::placeTile(config.layouts[1], Slot{0, 0, 4, 2}));
  pages::renameLayout(config, 1, "Lectures de la semaine\xC3\xA9");
  EXPECT_STREQ(config.layouts[1].name, "Lectures de la semaine");
  pages::freeLayout(config, 1);
  EXPECT_EQ(config.layouts[1].count, 0);
  EXPECT_STREQ(config.layouts[1].name, "");

  // A name left on a layout without tiles is dropped on load.
  pages::renameLayout(config, 3, "Stray");
  ASSERT_TRUE(pages::save(config));
  pages::Config loaded;
  ASSERT_TRUE(pages::load(loaded));
  EXPECT_STREQ(loaded.layouts[3].name, "");
}

TEST_F(BookOrbitHomePagesTest, NamesMatchWhateverTheirCase) {
  EXPECT_TRUE(pages::sameName("Library", "library"));
  EXPECT_TRUE(pages::sameName("CUSTOM 2", "Custom 2"));
  EXPECT_FALSE(pages::sameName("Library", "Library 2"));
  EXPECT_FALSE(pages::sameName("Lib", "Library"));
  // Only ASCII letters fold: "É" and "é" are other bytes.
  EXPECT_FALSE(pages::sameName("\xC3\x89t\xC3\xA9", "\xC3\xA9t\xC3\xA9"));
  EXPECT_TRUE(pages::sameName("", ""));
}

TEST_F(BookOrbitHomePagesTest, TilesStartOnTheirCellOrShiftBackIntoTheGrid) {
  EXPECT_TRUE(sameSlot(pages::tileFor(1, 2, 2, 1), Slot{1, 2, 2, 1}));
  EXPECT_TRUE(sameSlot(pages::tileFor(3, 2, 2, 1), Slot{2, 2, 2, 1}));
  EXPECT_TRUE(sameSlot(pages::tileFor(1, 2, 4, 2), Slot{0, 2, 4, 2}));
  EXPECT_TRUE(sameSlot(pages::tileFor(3, 5, 2, 2), Slot{2, 4, 2, 2}));
  EXPECT_TRUE(sameSlot(pages::tileFor(3, 5, 1, 1), Slot{3, 5, 1, 1}));
}

TEST_F(BookOrbitHomePagesTest, ARowCanCenterATwoWideTile) {
  pages::Config config;
  pages::CustomLayout& layout = config.layouts[0];
  ASSERT_TRUE(pages::placeTile(layout, Slot{0, 0, 1, 1}));
  ASSERT_TRUE(pages::placeTile(layout, Slot{1, 0, 2, 1}));
  ASSERT_TRUE(pages::placeTile(layout, Slot{3, 0, 1, 1}));
  ASSERT_TRUE(pages::placeTile(layout, Slot{1, 1, 2, 2}));
  ASSERT_EQ(layout.count, 4);
  EXPECT_TRUE(sameSlot(layout.slots[1], Slot{1, 0, 2, 1}));
  EXPECT_EQ(pages::tileAt(layout, 2, 0), 1);
  // Kept as drawn once saved.
  ASSERT_TRUE(pages::save(config));
  pages::Config loaded;
  ASSERT_TRUE(pages::load(loaded));
  ASSERT_EQ(loaded.layouts[0].count, 4);
  EXPECT_TRUE(sameSlot(loaded.layouts[0].slots[3], Slot{1, 1, 2, 2}));
  // Still inside the grid.
  EXPECT_FALSE(pages::placeTile(layout, Slot{3, 0, 2, 1}));
  EXPECT_FALSE(pages::placeTile(layout, Slot{1, 0, 4, 1}));
}

TEST_F(BookOrbitHomePagesTest, ANewTileReplacesThoseItOverlaps) {
  pages::CustomLayout layout;
  for (int column = 0; column < pages::kColumns; column++) {
    ASSERT_TRUE(pages::placeTile(layout, Slot{static_cast<uint8_t>(column), 1, 1, 1}));
  }
  ASSERT_TRUE(pages::placeTile(layout, Slot{0, 0, 4, 1}));
  ASSERT_EQ(layout.count, 5);
  EXPECT_TRUE(sameSlot(layout.slots[0], Slot{0, 0, 4, 1}));  // read first
  EXPECT_EQ(pages::tileAt(layout, 2, 1), 3);
  EXPECT_EQ(pages::tileAt(layout, 2, 4), -1);

  // A two-by-two over the first two cells of the row.
  ASSERT_TRUE(pages::placeTile(layout, Slot{0, 1, 2, 2}));
  ASSERT_EQ(layout.count, 4);
  EXPECT_TRUE(sameSlot(layout.slots[1], Slot{0, 1, 2, 2}));
  EXPECT_TRUE(sameSlot(layout.slots[2], Slot{2, 1, 1, 1}));
  EXPECT_EQ(pages::tileAt(layout, 1, 2), 1);

  pages::removeTile(layout, 0);
  ASSERT_EQ(layout.count, 3);
  EXPECT_TRUE(sameSlot(layout.slots[0], Slot{0, 1, 2, 2}));
  EXPECT_EQ(layout.slots[3].columns, 0);
  EXPECT_FALSE(pages::placeTile(layout, Slot{3, 0, 2, 1}));  // past the last column
  EXPECT_FALSE(pages::placeTile(layout, Slot{0, 5, 1, 2}));  // a size no widget draws
  EXPECT_EQ(layout.count, 3);
}

TEST_F(BookOrbitHomePagesTest, ALayoutHoldsAtMostSixteenTiles) {
  pages::CustomLayout layout;
  for (int i = 0; i < pages::kMaxSlots; i++) {
    ASSERT_TRUE(pages::placeTile(layout, Slot{static_cast<uint8_t>(i % 4), static_cast<uint8_t>(i / 4), 1, 1}));
  }
  EXPECT_FALSE(pages::placeTile(layout, Slot{0, 4, 1, 1}));
  EXPECT_EQ(layout.count, pages::kMaxSlots);
  // A tile that takes the place of others still fits.
  ASSERT_TRUE(pages::placeTile(layout, Slot{0, 3, 4, 2}));
  EXPECT_EQ(layout.count, 13);
}

TEST_F(BookOrbitHomePagesTest, TheEditorGoesThroughTheCustomLayoutsInUse) {
  pages::Config config;
  constexpr int kBuiltIn = static_cast<int>(Layout::Count);
  EXPECT_EQ(pages::layoutCount(config), kBuiltIn);
  ASSERT_TRUE(pages::placeTile(config.layouts[1], Slot{0, 0, 4, 2}));
  ASSERT_TRUE(pages::placeTile(config.layouts[3], Slot{0, 0, 2, 1}));
  EXPECT_EQ(pages::layoutCount(config), kBuiltIn + 2);
  EXPECT_EQ(pages::layoutPosition(config, Layout::Compact), kBuiltIn - 1);
  EXPECT_EQ(pages::layoutPosition(config, pages::customLayout(1)), kBuiltIn);
  EXPECT_EQ(pages::layoutPosition(config, pages::customLayout(3)), kBuiltIn + 1);
  EXPECT_EQ(pages::layoutAtPosition(config, kBuiltIn + 1), pages::customLayout(3));
  EXPECT_EQ(pages::layoutAtPosition(config, kBuiltIn + 2), Layout::Home);
  EXPECT_EQ(pages::layoutAtPosition(config, -1), pages::customLayout(3));
  EXPECT_FALSE(pages::layoutInUse(config, 1));
}
