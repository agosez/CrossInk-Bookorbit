#include <gtest/gtest.h>

#include <vector>

#include "BookOrbitNewBooks.h"
#include "BookOrbitSleepSyncRepeat.h"

namespace {

using BookOrbitNewBooks::Entry;
using BookOrbitNewBooks::MAX_BOOKS;

Entry book(const int32_t id, const uint32_t addedAt) {
  Entry entry;
  entry.id = id;
  entry.addedAt = addedAt;
  return entry;
}

std::vector<int32_t> ids(const Entry (&list)[MAX_BOOKS], const int count) {
  std::vector<int32_t> out;
  for (int i = 0; i < count; i++) out.push_back(list[i].id);
  return out;
}

TEST(BookOrbitNewBooksTest, OneRunListsTheNewestAddedFirst) {
  // Download Missing Books walks the library newest first.
  Entry list[MAX_BOOKS];
  int count = 0;
  count = BookOrbitNewBooks::place(list, count, book(30, 300));
  count = BookOrbitNewBooks::place(list, count, book(20, 200));
  count = BookOrbitNewBooks::place(list, count, book(10, 100));
  EXPECT_EQ(ids(list, count), (std::vector<int32_t>{30, 20, 10}));
}

TEST(BookOrbitNewBooksTest, ABacklogOfOlderBooksNeverPushesNewOnesOff) {
  // The first nights fetch a big library: the books added last stay on the shelf.
  Entry list[MAX_BOOKS];
  int count = 0;
  for (int32_t id = 100; id > 0; id--) count = BookOrbitNewBooks::place(list, count, book(id, 1000u + id));
  EXPECT_EQ(count, MAX_BOOKS);
  EXPECT_EQ(ids(list, count), (std::vector<int32_t>{100, 99, 98, 97, 96, 95, 94, 93}));
  // A book added to BookOrbit since goes first, the oldest one leaves.
  count = BookOrbitNewBooks::place(list, count, book(500, 5000));
  EXPECT_EQ(ids(list, count), (std::vector<int32_t>{500, 100, 99, 98, 97, 96, 95, 94}));
  // The backlog the next night carries on with stays off.
  count = BookOrbitNewBooks::place(list, count, book(50, 1050));
  EXPECT_EQ(ids(list, count), (std::vector<int32_t>{500, 100, 99, 98, 97, 96, 95, 94}));
}

TEST(BookOrbitNewBooksTest, TiesKeepTheDownloadOrderAndUndatedBooksSinkBelow) {
  Entry list[MAX_BOOKS];
  int count = 0;
  // An older list's books, without dates.
  count = BookOrbitNewBooks::place(list, count, book(7, 0));
  count = BookOrbitNewBooks::place(list, count, book(8, 0));
  EXPECT_EQ(ids(list, count), (std::vector<int32_t>{7, 8}));
  // Added at the same moment: the catalog's order, which the downloads follow.
  count = BookOrbitNewBooks::place(list, count, book(3, 50));
  count = BookOrbitNewBooks::place(list, count, book(2, 50));
  EXPECT_EQ(ids(list, count), (std::vector<int32_t>{3, 2, 7, 8}));
}

TEST(BookOrbitNewBooksTest, ABookComesOnceAndMovesToItsPlace) {
  Entry list[MAX_BOOKS];
  int count = 0;
  count = BookOrbitNewBooks::place(list, count, book(1, 10));
  count = BookOrbitNewBooks::place(list, count, book(2, 20));
  count = BookOrbitNewBooks::place(list, count, book(1, 30));
  EXPECT_EQ(ids(list, count), (std::vector<int32_t>{1, 2}));
}

TEST(BookOrbitSleepSyncRepeatTest, CyclesThroughTheChoices) {
  using namespace BookOrbitSleepSyncRepeat;
  EXPECT_EQ(sanitizeHours(4), 4);
  EXPECT_EQ(sanitizeHours(5), DEFAULT_HOURS);
  EXPECT_EQ(sanitizeHours(0), 0);
  std::vector<uint8_t> seen;
  uint8_t hours = 0;
  for (size_t i = 0; i < OPTION_COUNT; i++) {
    seen.push_back(hours);
    hours = nextHours(hours);
  }
  EXPECT_EQ(seen, (std::vector<uint8_t>{0, 2, 4, 8, 12, 24}));
  EXPECT_EQ(hours, 0);
  EXPECT_EQ(nextHours(5), 8);  // an unknown value counts as the default
}

TEST(BookOrbitSleepSyncRepeatTest, ArmsOnlyWhenOnAndTheBatteryCanAffordIt) {
  using namespace BookOrbitSleepSyncRepeat;
  EXPECT_EQ(intervalUs(4), 4ULL * 3600ULL * 1000000ULL);
  EXPECT_EQ(intervalUs(0), 0ULL);
  EXPECT_TRUE(shouldArm(4, 80, false));
  EXPECT_FALSE(shouldArm(0, 80, false));
  EXPECT_FALSE(shouldArm(4, MIN_BATTERY_PERCENT - 1, false));
  EXPECT_TRUE(shouldArm(4, MIN_BATTERY_PERCENT - 1, true));
  EXPECT_TRUE(shouldArm(4, MIN_BATTERY_PERCENT, false));
}

}  // namespace
