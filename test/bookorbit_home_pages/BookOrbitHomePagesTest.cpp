#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <vector>

#include "BookOrbitHomePagesStore.h"
#include "HalStorage.h"

namespace pages = BookOrbitHomePages;
using pages::Layout;
using pages::Widget;

namespace {
constexpr char kPath[] = "/.crosspoint/bookorbit_home_pages.bin";

bool allowedSize(const pages::Slot& slot) {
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

class BookOrbitHomePagesTest : public ::testing::Test {
 protected:
  void SetUp() override { Storage.reset(); }
};
}  // namespace

TEST_F(BookOrbitHomePagesTest, EveryLayoutTilesTheGridExactly) {
  for (int l = 0; l < static_cast<int>(Layout::Count); l++) {
    const auto layout = static_cast<Layout>(l);
    const int count = pages::slotCount(layout);
    ASSERT_GT(count, 0) << "layout " << l;
    ASSERT_LE(count, pages::kMaxSlots) << "layout " << l;
    int covered[pages::kRows][pages::kColumns] = {};
    int previousRow = -1;
    int previousColumn = -1;
    for (int i = 0; i < count; i++) {
      const pages::Slot slot = pages::slotAt(layout, i);
      EXPECT_TRUE(allowedSize(slot)) << "layout " << l << " slot " << i;
      EXPECT_EQ(slot.column % slot.columns, 0) << "layout " << l << " slot " << i << " is off its column grid";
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
  EXPECT_EQ(pages::slotAt(Layout::Home, -1).columns, 0);
  EXPECT_EQ(pages::slotAt(Layout::Home, pages::slotCount(Layout::Home)).columns, 0);
  EXPECT_EQ(pages::slotCount(Layout::Count), 0);
}

TEST_F(BookOrbitHomePagesTest, DefaultsFillEverySlotOfTheirLayout) {
  for (const bool stats : {false, true}) {
    for (const bool badge : {false, true}) {
      for (const bool highlight : {false, true}) {
        const pages::DefaultInputs inputs{stats, badge, highlight};
        for (int p = 0; p < pages::kPageCount; p++) {
          const pages::Page page = pages::defaultPage(p, inputs);
          EXPECT_EQ(widgetCount(page), pages::slotCount(page.layout)) << "page " << p;
          for (int i = 0; i < pages::slotCount(page.layout); i++) EXPECT_NE(page.widgets[i], Widget::None);
        }
      }
    }
  }
}

TEST_F(BookOrbitHomePagesTest, DefaultsFollowTodaysScreens) {
  const pages::Page home = pages::defaultPage(0, {true, false, false});
  EXPECT_EQ(home.layout, Layout::Home);
  EXPECT_EQ(home.widgets[0], Widget::CurrentBook);
  EXPECT_EQ(home.widgets[5], Widget::AlsoReading);

  const pages::Page reading = pages::defaultPage(0, {false, false, false});
  EXPECT_EQ(reading.layout, Layout::Reading);
  EXPECT_EQ(reading.widgets[3], Widget::Card);

  EXPECT_EQ(pages::defaultPage(1, {}).layout, Layout::Library);

  const pages::Page stats = pages::defaultPage(2, {true, true, true});
  EXPECT_EQ(stats.layout, Layout::Stats);
  EXPECT_EQ(stats.widgets[2], Widget::Badge);
  EXPECT_EQ(stats.widgets[6], Widget::Highlight);

  const pages::Page plain = pages::defaultPage(2, {true, false, false});
  EXPECT_EQ(plain.layout, Layout::StatsWide);
  EXPECT_EQ(plain.widgets[5], Widget::Activity);
}

TEST_F(BookOrbitHomePagesTest, NoFileLeavesEveryPageToItsDefault) {
  pages::Config config;
  config.flags[0] = pages::PAGE_CUSTOM;
  EXPECT_FALSE(pages::load(config));
  for (const uint8_t flags : config.flags) EXPECT_EQ(flags, 0);
  EXPECT_EQ(pages::shownPage(config, 0, {}).layout, Layout::Home);
}

TEST_F(BookOrbitHomePagesTest, SavedPagesComeBack) {
  pages::Config config;
  config.flags[1] = pages::PAGE_CUSTOM;
  config.pages[1].layout = Layout::Compact;
  for (int i = 0; i < pages::slotCount(Layout::Compact); i++) {
    config.pages[1].widgets[i] = static_cast<Widget>(1 + i % (static_cast<int>(Widget::Count) - 1));
  }
  ASSERT_TRUE(pages::save(config));
  ASSERT_NE(Storage.bytes(kPath), nullptr);
  EXPECT_EQ(Storage.bytes(kPath)->size(), 8u + 3u * (2u + pages::kMaxSlots));

  pages::Config loaded;
  ASSERT_TRUE(pages::load(loaded));
  EXPECT_EQ(loaded.flags[0], 0);
  EXPECT_EQ(loaded.flags[1], pages::PAGE_CUSTOM);
  const pages::Page shown = pages::shownPage(loaded, 1, {});
  EXPECT_EQ(shown.layout, Layout::Compact);
  EXPECT_EQ(std::memcmp(shown.widgets, config.pages[1].widgets, sizeof(shown.widgets)), 0);
  // The other pages keep their defaults.
  EXPECT_EQ(pages::shownPage(loaded, 0, {}).layout, Layout::Home);
}

TEST_F(BookOrbitHomePagesTest, UnknownWidgetsKeepThatPageToItsDefault) {
  pages::Config config;
  for (uint8_t& flags : config.flags) flags = pages::PAGE_CUSTOM;
  for (pages::Page& page : config.pages) page.layout = Layout::Bands;
  ASSERT_TRUE(pages::save(config));

  // A newer firmware's widget on the second page.
  std::vector<uint8_t> bytes = *Storage.bytes(kPath);
  bytes[8 + (2 + pages::kMaxSlots) + 2] = static_cast<uint8_t>(Widget::Count);
  Storage.put(kPath, bytes);

  pages::Config loaded;
  ASSERT_TRUE(pages::load(loaded));
  EXPECT_EQ(loaded.flags[0], pages::PAGE_CUSTOM);
  EXPECT_EQ(loaded.flags[1], 0);
  EXPECT_EQ(loaded.flags[2], pages::PAGE_CUSTOM);
}

TEST_F(BookOrbitHomePagesTest, OtherVersionsAreIgnored) {
  pages::Config config;
  config.flags[0] = pages::PAGE_CUSTOM;
  ASSERT_TRUE(pages::save(config));
  std::vector<uint8_t> bytes = *Storage.bytes(kPath);
  bytes[4] = 2;
  Storage.put(kPath, bytes);
  pages::Config loaded;
  EXPECT_FALSE(pages::load(loaded));
  EXPECT_EQ(loaded.flags[0], 0);

  Storage.put(kPath, std::vector<uint8_t>(bytes.begin(), bytes.begin() + 20));
  EXPECT_FALSE(pages::load(loaded));
}
