#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "BookOrbitChangeJournal.h"
#include "HalStorage.h"

namespace {
using Books = std::vector<std::string>;
constexpr const char* JOURNAL = "/.crosspoint/bookorbit_changed.bin";

class BookOrbitChangeJournalTest : public ::testing::Test {
 protected:
  void SetUp() override { Storage.reset(); }
};
}  // namespace

TEST_F(BookOrbitChangeJournalTest, ListsEachEpubOnceInTheOrderNoted) {
  BookOrbitChangeJournal::note("/b.epub");
  BookOrbitChangeJournal::note("/a.EPUB");
  BookOrbitChangeJournal::note("/b.epub");
  EXPECT_EQ(BookOrbitChangeJournal::books(), (Books{"/b.epub", "/a.EPUB"}));
}

TEST_F(BookOrbitChangeJournalTest, LeavesOtherFormatsOut) {
  BookOrbitChangeJournal::note("/notes.txt");
  BookOrbitChangeJournal::note("/comic.xtc");
  BookOrbitChangeJournal::note(".epub");
  EXPECT_TRUE(BookOrbitChangeJournal::books().empty());
  EXPECT_FALSE(Storage.exists(JOURNAL));
}

TEST_F(BookOrbitChangeJournalTest, ForgetsOneBookAndKeepsTheOthers) {
  BookOrbitChangeJournal::note("/a.epub");
  BookOrbitChangeJournal::note("/b.epub");
  BookOrbitChangeJournal::forget("/a.epub");
  BookOrbitChangeJournal::forget("/missing.epub");
  EXPECT_EQ(BookOrbitChangeJournal::books(), (Books{"/b.epub"}));
}

TEST_F(BookOrbitChangeJournalTest, FollowsMovesAndDeletes) {
  BookOrbitChangeJournal::note("/a.epub");
  BookOrbitChangeJournal::note("/b.epub");
  BookOrbitChangeJournal::note("/c.epub");
  BookOrbitChangeJournal::renamePath("/a.epub", "/Read/a.epub");
  // Moved onto a book already listed: one entry stays.
  BookOrbitChangeJournal::renamePath("/b.epub", "/c.epub");
  BookOrbitChangeJournal::removePath("/c.epub");
  EXPECT_EQ(BookOrbitChangeJournal::books(), (Books{"/Read/a.epub"}));
}

TEST_F(BookOrbitChangeJournalTest, DropsTheOldestBookWhenFull) {
  for (size_t i = 0; i <= BookOrbitChangeJournal::MAX_BOOKS; i++) {
    BookOrbitChangeJournal::note("/" + std::to_string(i) + ".epub");
  }
  const Books books = BookOrbitChangeJournal::books();
  ASSERT_EQ(books.size(), BookOrbitChangeJournal::MAX_BOOKS);
  EXPECT_EQ(books.front(), "/1.epub");
  EXPECT_EQ(books.back(), "/" + std::to_string(BookOrbitChangeJournal::MAX_BOOKS) + ".epub");
}

TEST_F(BookOrbitChangeJournalTest, StartsOverFromACorruptList) {
  BookOrbitChangeJournal::note("/a.epub");
  BookOrbitChangeJournal::note("/b.epub");
  for (const std::string& path : {std::string(JOURNAL), std::string(JOURNAL) + ".bak"}) {
    if (auto* bytes = Storage.bytes(path)) (*bytes)[0] ^= 0xFF;
  }
  EXPECT_TRUE(BookOrbitChangeJournal::books().empty());
  BookOrbitChangeJournal::note("/c.epub");
  EXPECT_EQ(BookOrbitChangeJournal::books(), (Books{"/c.epub"}));
}
