// The YearReader stub below leaves the header's private fields unread.
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wunused-private-field"
#endif

#include <HalStorage.h>
#include <ReadingDailyMinutes.h>
#include <gtest/gtest.h>

#include "BookOrbitHomeStore.h"
#include "activities/reader/BookReadingStats.h"
#include "activities/reader/GlobalReadingStats.h"
#include "components/themes/bookorbit/BookOrbitHomeModel.h"
#include "components/themes/bookorbit/BookOrbitHomeReadingData.h"

// What compute() asks of the rest of the firmware: no server snapshot, no current book.
namespace BookOrbitHomeStore {
YearReader::YearReader() = default;
YearReader::~YearReader() = default;
uint16_t YearReader::minutes(uint32_t) { return 0; }
}  // namespace BookOrbitHomeStore
uint16_t GlobalReadingStats::displayLongestReadingStreak() const { return longestReadingStreak; }
bool BookReadingStats::estimatedTimeLeft(float, uint32_t&) const { return false; }

namespace {
ReadingStatsDateTime at(const uint16_t year, const uint8_t month, const uint8_t day, const uint8_t hour) {
  ReadingStatsDateTime dateTime;
  dateTime.date.year = year;
  dateTime.date.month = month;
  dateTime.date.day = day;
  dateTime.hour = hour;
  return dateTime;
}

void readFor(const ReadingStatsDateTime& start, const uint32_t seconds) {
  ReadingDailyMinutes::record(&start, seconds);
}
}  // namespace

class BookOrbitHomeReadingDataTest : public testing::Test {
 protected:
  void SetUp() override { Storage.reset(); }

  void computeOn(const ReadingStatsDateTime& today) {
    BookOrbitHomeSource source;
    source.stats = &stats;
    reading.compute(source, nullptr, true, true, today);
  }

  GlobalReadingStats stats;
  BookOrbitHomeReadingData reading;
};

TEST_F(BookOrbitHomeReadingDataTest, CountsTheLastDaysOfTheWindow) {
  readFor(at(2026, 12, 6, 9), 1200);  // Sunday
  readFor(at(2026, 12, 7, 9), 600);   // Monday, today
  computeOn(at(2026, 12, 7, 10));

  EXPECT_EQ(reading.yearCellCount, 51 * 7 + 1);
  EXPECT_EQ(reading.weekMinutes[5], 20u);
  EXPECT_EQ(reading.weekMinutes[6], 10u);
  EXPECT_EQ(reading.weekTotal, 30u);
  EXPECT_EQ(reading.lastSevenDays, 0x60);
  EXPECT_EQ(reading.streak, 2);
  EXPECT_EQ(reading.weekdayMinutes[0], 10u);
  EXPECT_EQ(reading.weekdayMinutes[6], 20u);
  EXPECT_EQ(reading.yearDaysRead, 2);
  EXPECT_EQ(reading.yearLevel(reading.yearCellCount - 1), 1);
  EXPECT_EQ(reading.yearLevel(reading.yearCellCount - 2), 2);
}

// A clock chip that lost its time reads 2000-01-01, where day indexes start: the window
// then starts before day 0. compute() wrote far before weekMinutes and corrupted the
// heap of every X3 opening Home (#146).
TEST_F(BookOrbitHomeReadingDataTest, AClockStillIn2000KeepsTheWindowInBounds) {
  readFor(at(2000, 1, 3, 9), 600);  // Monday
  computeOn(at(2000, 1, 3, 10));

  EXPECT_EQ(reading.yearCellCount, 51 * 7 + 1);
  EXPECT_EQ(reading.weekMinutes[6], 10u);
  EXPECT_EQ(reading.weekTotal, 10u);
  EXPECT_EQ(reading.lastSevenDays, 0x40);
  EXPECT_EQ(reading.streak, 1);
  EXPECT_EQ(reading.weekdayMinutes[0], 10u);
  EXPECT_EQ(reading.yearDaysRead, 1);
  EXPECT_EQ(reading.yearMinutes, 10u);
  EXPECT_EQ(reading.yearLevel(reading.yearCellCount - 1), 1);
  EXPECT_EQ(reading.yearLevel(0), 0);
}

TEST_F(BookOrbitHomeReadingDataTest, TheFirstDayOf2000IsTheWindowsLast) {
  readFor(at(2000, 1, 1, 9), 1800);  // Saturday
  computeOn(at(2000, 1, 1, 10));

  EXPECT_EQ(reading.yearCellCount, 5 + 51 * 7 + 1);
  EXPECT_EQ(reading.weekMinutes[6], 30u);
  EXPECT_EQ(reading.weekTotal, 30u);
  EXPECT_EQ(reading.lastSevenDays, 0x40);
  EXPECT_EQ(reading.streak, 1);
  EXPECT_EQ(reading.weekdayMinutes[5], 30u);
  EXPECT_EQ(reading.yearDaysRead, 1);
}
