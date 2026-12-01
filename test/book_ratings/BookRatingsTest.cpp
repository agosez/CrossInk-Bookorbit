#include <gtest/gtest.h>

#include <cstring>
#include <memory>
#include <string>

#include "network/BookRatings.h"

namespace {

using BookRatings::Entry;
using BookRatings::Table;

constexpr char HASH_A[] = "0123456789abcdef0123456789abcdef";
constexpr char HASH_B[] = "fedcba9876543210fedcba9876543210";

std::string hashNumber(const size_t n) {
  char hash[BookRatings::HASH_LENGTH + 1];
  snprintf(hash, sizeof(hash), "%032zx", n);
  return hash;
}

std::string serialized(const Table& table) {
  std::string text;
  char line[BookRatings::MAX_LINE_LENGTH];
  for (size_t i = 0; i < table.count; ++i) {
    const size_t length = BookRatings::serializeLine(table.entries[i], line, sizeof(line));
    EXPECT_GT(length, 0u);
    text.append(line, length);
  }
  return text;
}

TEST(BookRatingsTest, ReadsAndWritesTheFile) {
  const std::string text = std::string(HASH_A) + " 4 1 0\n" + HASH_B + " 2 0 1234567890123\r\n";
  auto table = std::make_unique<Table>();
  BookRatings::parse(text.c_str(), text.size(), *table);
  ASSERT_EQ(table->count, 2u);
  EXPECT_STREQ(table->entries[0].hash, HASH_A);
  EXPECT_EQ(table->entries[0].stars, 4);
  EXPECT_TRUE(table->entries[0].pending);
  EXPECT_EQ(table->entries[0].bookId, 0);
  EXPECT_EQ(table->entries[1].stars, 2);
  EXPECT_FALSE(table->entries[1].pending);
  EXPECT_EQ(table->entries[1].bookId, 1234567890123LL);
  EXPECT_EQ(serialized(*table), std::string(HASH_A) + " 4 1 0\n" + HASH_B + " 2 0 1234567890123\n");
}

TEST(BookRatingsTest, KeepsTheBooksPathHash) {
  // Lines from before the path hash read as before; a path hash follows the id when known.
  const std::string text = std::string(HASH_A) + " 4 1 0\n" + HASH_B + " 2 0 77 00ff00ff00ff00FF\n";
  auto table = std::make_unique<Table>();
  BookRatings::parse(text.c_str(), text.size(), *table);
  ASSERT_EQ(table->count, 2u);
  EXPECT_EQ(table->entries[0].pathHash, 0u);
  EXPECT_EQ(table->entries[1].bookId, 77);
  EXPECT_EQ(table->entries[1].pathHash, 0x00ff00ff00ff00ffULL);
  EXPECT_EQ(serialized(*table), std::string(HASH_A) + " 4 1 0\n" + HASH_B + " 2 0 77 00ff00ff00ff00ff\n");
  EXPECT_EQ(BookRatings::starsForPath(*table, 0x00ff00ff00ff00ffULL), 2);
  EXPECT_EQ(BookRatings::starsForPath(*table, 0x1234), 0);
  EXPECT_EQ(BookRatings::starsForPath(*table, 0), 0);  // unknown places never match

  // A path hash that is too short, too long or not hex: the line is skipped.
  const std::string bad = std::string(HASH_A) + " 4 1 0 00ff\n" + HASH_A + " 4 1 0 00ff00ff00ff00ff0\n" + HASH_A +
                          " 4 1 0 00ff00ff00ff00fg\n" + HASH_A + " 4 1 0 \n";
  BookRatings::parse(bad.c_str(), bad.size(), *table);
  EXPECT_EQ(table->count, 0u);
}

TEST(BookRatingsTest, RatingAndServerRatingsRecordWhereTheBookIs) {
  auto table = std::make_unique<Table>();
  ASSERT_TRUE(BookRatings::rate(*table, HASH_A, 3, 0, 0xabc));
  EXPECT_EQ(table->entries[0].pathHash, 0xabcu);
  // Rated again from a screen that does not know the path: the place it had is kept.
  ASSERT_TRUE(BookRatings::rate(*table, HASH_A, 4, 0));
  EXPECT_EQ(table->entries[0].pathHash, 0xabcu);
  // A rating waiting to be sent keeps its stars, but the book's new place is recorded.
  EXPECT_TRUE(BookRatings::takeServerRating(*table, HASH_A, 0, 1, 0xdef));
  EXPECT_EQ(table->entries[0].stars, 4);
  EXPECT_EQ(table->entries[0].pathHash, 0xdefu);
  EXPECT_FALSE(BookRatings::takeServerRating(*table, HASH_A, 0, 1, 0xdef));
  // Rated in BookOrbit and never here: it shows in the lists.
  EXPECT_TRUE(BookRatings::takeServerRating(*table, HASH_B, 0, 5, 0x123));
  EXPECT_EQ(BookRatings::starsForPath(*table, 0x123), 5);
  EXPECT_EQ(BookRatings::starsForPath(*table, 0xdef), 4);
}

TEST(BookRatingsTest, ListShowsTheNewestRatingForAPlace) {
  // A book replaced at the same path: its old entry stays until it ages out, but the list
  // shows the newer one.
  auto table = std::make_unique<Table>();
  ASSERT_TRUE(BookRatings::rate(*table, HASH_A, 2, 0, 0x55));
  ASSERT_TRUE(BookRatings::takeServerRating(*table, HASH_B, 0, 5, 0x55));
  EXPECT_EQ(BookRatings::starsForPath(*table, 0x55), 5);
}

TEST(BookRatingsTest, SkipsMalformedLines) {
  const std::string good = std::string(HASH_A) + " 3 0 7";
  const std::string text = std::string("short 3 0 7\n") + HASH_B + " 6 0 7\n" + HASH_B + " 3 2 7\n" + HASH_B +
                           " 3 0 x\n" + HASH_B + " 3 0\n" + "zz" + std::string(30, '0') + " 3 0 7\n" + good;
  auto table = std::make_unique<Table>();
  BookRatings::parse(text.c_str(), text.size(), *table);
  ASSERT_EQ(table->count, 1u);  // only the last line, which lacks its newline
  EXPECT_STREQ(table->entries[0].hash, HASH_A);
  EXPECT_EQ(table->entries[0].bookId, 7);
}

TEST(BookRatingsTest, RatingMakesTheEntryNewestAndPending) {
  auto table = std::make_unique<Table>();
  ASSERT_TRUE(BookRatings::rate(*table, HASH_A, 3, 0));
  ASSERT_TRUE(BookRatings::rate(*table, HASH_B, 5, 42));
  table->entries[1].pending = false;
  // Rated again: moved last, pending again, and the id it already had is kept.
  ASSERT_TRUE(BookRatings::rate(*table, HASH_B, 1, 0));
  ASSERT_EQ(table->count, 2u);
  EXPECT_STREQ(table->entries[1].hash, HASH_B);
  EXPECT_EQ(table->entries[1].stars, 1);
  EXPECT_TRUE(table->entries[1].pending);
  EXPECT_EQ(table->entries[1].bookId, 42);
  EXPECT_EQ(BookRatings::find(*table, "FEDCBA9876543210FEDCBA9876543210"), 1);
  EXPECT_FALSE(BookRatings::rate(*table, "not a hash", 3, 0));
  EXPECT_FALSE(BookRatings::rate(*table, HASH_A, 6, 0));
}

TEST(BookRatingsTest, AFullTableDropsTheOldestSentRatingFirst) {
  auto table = std::make_unique<Table>();
  for (size_t i = 0; i < BookRatings::MAX_ENTRIES; ++i) {
    ASSERT_TRUE(BookRatings::rate(*table, hashNumber(i).c_str(), 3, 0));
  }
  table->entries[5].pending = false;
  ASSERT_TRUE(BookRatings::rate(*table, hashNumber(1000).c_str(), 4, 0));
  EXPECT_EQ(table->count, BookRatings::MAX_ENTRIES);
  EXPECT_EQ(BookRatings::find(*table, hashNumber(5).c_str()), -1);
  EXPECT_EQ(BookRatings::find(*table, hashNumber(0).c_str()), 0);
  // Every one waiting: the oldest of all goes.
  ASSERT_TRUE(BookRatings::rate(*table, hashNumber(1001).c_str(), 4, 0));
  EXPECT_EQ(BookRatings::find(*table, hashNumber(0).c_str()), -1);
  EXPECT_EQ(table->count, BookRatings::MAX_ENTRIES);
}

TEST(BookRatingsTest, ServerRatingNeverOverwritesOneWaitingToBeSent) {
  auto table = std::make_unique<Table>();
  // Unrated there and unknown here: nothing to remember.
  EXPECT_FALSE(BookRatings::takeServerRating(*table, HASH_A, 9, 0));
  EXPECT_EQ(table->count, 0u);
  // Rated there: the end screen starts from it.
  EXPECT_TRUE(BookRatings::takeServerRating(*table, HASH_A, 9, 4));
  ASSERT_EQ(table->count, 1u);
  EXPECT_EQ(table->entries[0].stars, 4);
  EXPECT_FALSE(table->entries[0].pending);
  EXPECT_EQ(table->entries[0].bookId, 9);
  // Cleared there: cleared here.
  EXPECT_TRUE(BookRatings::takeServerRating(*table, HASH_A, 9, 0));
  EXPECT_EQ(table->entries[0].stars, 0);
  EXPECT_FALSE(BookRatings::takeServerRating(*table, HASH_A, 9, 0));
  // Rated here since: ours is newer and waits for the sync.
  ASSERT_TRUE(BookRatings::rate(*table, HASH_A, 2, 0));
  EXPECT_FALSE(BookRatings::takeServerRating(*table, HASH_A, 9, 5));
  EXPECT_EQ(table->entries[0].stars, 2);
  EXPECT_TRUE(table->entries[0].pending);
}

TEST(BookRatingsTest, StarsStayWithinZeroToFive) {
  EXPECT_EQ(BookRatings::stepStars(0, false), 0);
  EXPECT_EQ(BookRatings::stepStars(0, true), 1);
  EXPECT_EQ(BookRatings::stepStars(4, true), 5);
  EXPECT_EQ(BookRatings::stepStars(5, true), 5);
  EXPECT_EQ(BookRatings::stepStars(5, false), 4);
}

TEST(BookRatingsTest, RefusesEntriesItCannotWrite) {
  Entry entry;
  char line[BookRatings::MAX_LINE_LENGTH];
  EXPECT_EQ(BookRatings::serializeLine(entry, line, sizeof(line)), 0u);  // no hash
  memcpy(entry.hash, HASH_A, sizeof(HASH_A));
  entry.stars = 6;
  EXPECT_EQ(BookRatings::serializeLine(entry, line, sizeof(line)), 0u);
  entry.stars = 5;
  entry.bookId = INT64_MAX;
  entry.pathHash = UINT64_MAX;  // the longest line there is
  const size_t length = BookRatings::serializeLine(entry, line, sizeof(line));
  ASSERT_GT(length, 0u);
  EXPECT_EQ(length, BookRatings::MAX_LINE_LENGTH - 1);
  Entry back;
  ASSERT_TRUE(BookRatings::parseLine(line, line + length - 1, back));
  EXPECT_EQ(back.bookId, INT64_MAX);
  EXPECT_EQ(back.pathHash, UINT64_MAX);
  EXPECT_EQ(BookRatings::serializeLine(entry, line, BookRatings::MAX_LINE_LENGTH - 1), 0u);
}

}  // namespace
