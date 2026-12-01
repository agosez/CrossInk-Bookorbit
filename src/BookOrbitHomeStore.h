#pragma once

#include <BookOrbitHomeShelfSource.h>
#include <HalStorage.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

/**
 * What the BookOrbit Home shows from the server, kept on the SD card so opening Home
 * never touches the network: a sync (behind the sleep screen, or from the Home tile)
 * writes it, and Home only reads. Layout in docs/file-formats.md.
 */
struct BookOrbitHomeBook {
  static constexpr uint8_t NO_PROGRESS = 0xFF;

  int32_t id = 0;
  uint32_t coverVersion = 0;  // hash of the server's updatedAt: a new cover gets a new file
  uint8_t progress = NO_PROGRESS;
  bool hasCover = false;
  char title[46] = {};
};

// One shelf the pages list, as the sync that wrote it fetched it. A slot finds it by its
// source, so a shelf chosen since then waits for the next sync.
struct BookOrbitHomeShelf {
  static constexpr int BOOK_COUNT = 4;

  BookOrbitHomeShelfSource source;  // a collection or SmartScope is titled by its name
  uint8_t count = 0;
  BookOrbitHomeBook books[BOOK_COUNT];
};

struct BookOrbitHomeSnapshot {
  static constexpr int CONTINUE_COUNT = 3;
  static constexpr int SHELVES = 6;  // as many as the pages list together

  uint32_t generatedAt = 0;  // Unix seconds, 0 when the clock was not set
  uint32_t fetchDay = 0;     // local day index of the fetch
  // This device's finished-book count at the fetch: the ones finished since then count
  // toward the goal until the server knows of them.
  uint32_t localFinishedAtFetch = 0;
  int32_t totalBooks = -1;
  int32_t authors = -1;
  int32_t series = -1;
  int32_t collections = -1;
  int32_t continueTotal = -1;  // the catalog's Continue Reading listing: EPUBs being read
  int16_t goalBooks = 0;       // 0: no yearly goal configured on the server
  int16_t goalCompleted = 0;
  int16_t goalYear = 0;
  int16_t currentStreak = 0;
  int16_t longestStreak = 0;
  uint16_t badgeProgress = 0;
  uint16_t badgeThreshold = 0;  // 0: no next badge
  uint32_t yearFirstDay = 0;    // local day index of the first entry after this struct
  uint16_t yearDayCount = 0;
  uint8_t lastSevenDays = 0;  // bit 0 is six days before fetchDay, bit 6 is fetchDay
  uint8_t continueCount = 0;
  uint8_t shelfCount = 0;  // the shelves in use, from the first
  char displayName[24] = {};
  char badgeName[32] = {};
  char highlightText[180] = {};
  char highlightBook[46] = {};
  BookOrbitHomeBook continueReading[CONTINUE_COUNT];
  BookOrbitHomeShelf shelves[SHELVES];
};

namespace BookOrbitHomeStore {

using StopCheck = bool (*)();

// The shelves Home's pages list, and the covers they draw at which sizes:
// BookOrbitHomeCovers works it out from the pages shown. A sync fetches those shelves,
// in this order; each size is a file of its own, because rescaling a dithered 1-bit
// image aliases badly. About 600 bytes: callers beside a TLS session keep it on the heap.
struct CoverPlan {
  enum class List : uint8_t {
    CurrentBook,  // the first recent book, whose cover comes from the card
    Rows,         // the other recent books, then the snapshot's Continue Reading
    Shelf,        // one of shelves[]
  };
  struct Size {
    List list = List::CurrentBook;
    uint8_t shelf = 0;  // for a Shelf size, its index in shelves[]
    uint8_t books = 0;  // how many of the list's first books are drawn at this size
    int16_t width = 0;
    int16_t height = 0;
  };
  // Three sizes for the current book and for each shelf, one for the rows.
  static constexpr int MAX_SIZES = 4 + 3 * BookOrbitHomeSnapshot::SHELVES;

  // Empties the plan in place: a temporary to assign from would sit on the stack.
  void clear() {
    shelfCount = 0;
    count = 0;
  }
  // The shelf's index, the same for every slot that lists it; -1 once the plan holds as
  // many as a snapshot does.
  int addShelf(const BookOrbitHomeShelfSource& source);
  // A size already planned for that list keeps the larger book count. shelf is a Shelf
  // size's index in shelves[].
  void add(List list, int books, int width, int height, int shelf = 0);

  std::array<BookOrbitHomeShelfSource, BookOrbitHomeSnapshot::SHELVES> shelves{};
  int shelfCount = 0;
  std::array<Size, MAX_SIZES> sizes{};
  int count = 0;
};

// Reads the saved snapshot. False when there is none or it comes from another version.
bool load(BookOrbitHomeSnapshot& out);

// Replaces the snapshot from the server, then fetches the covers the plan draws and the
// card lacks at some size. Needs Wi-Fi up. shouldStop, when set, is checked between
// requests. The local reading the new snapshot cannot hold, what still waits in the
// books' upload queues, becomes the pending time of ReadingDailyMinutes.
bool refresh(StopCheck shouldStop, const CoverPlan& plan);

// Whether the heap now holds what a request to the server takes: wolfSSL's handshake,
// which churns through tens of KB, and the SDK's response headers.
bool hasHeapForFetch();

// The most collections and SmartScopes refreshShelfOptions() saves, together.
constexpr int MAX_SHELF_OPTIONS = 64;

// Saves the server's collections and SmartScopes for the shelf settings to pick from,
// collections first. Needs Wi-Fi up.
bool refreshShelfOptions();

// The collections or SmartScopes the last refreshShelfOptions() saved. False when it
// never ran or its file is unreadable, which leaves out empty.
bool loadShelfOptions(BookOrbitHomeShelfKind kind, std::vector<BookOrbitHomeShelfSource>& out);
// How many of each it saved; false as above, with both at 0.
bool countShelfOptions(unsigned& collections, unsigned& smartScopes);

// The snapshot's shelf listing that source; null when no sync fetched it yet.
const BookOrbitHomeShelf* findShelf(const BookOrbitHomeSnapshot& snapshot, const BookOrbitHomeShelfSource& source);

// True when the plan draws a fetched cover at a size not decoded yet.
bool hasPendingCovers(const CoverPlan& plan);

// Turns fetched covers into the BMPs Home draws, at each size the plan lists. The JPEG
// decoder needs about 53 KB of contiguous heap, which never exists beside Wi-Fi on the
// C3, so this runs with the radio off; a size it has no room for waits for the next call.
// The JPEG stays on the card, so a page drawing the cover at a new size needs no sync.
void decodePendingCovers(StopCheck shouldStop, const CoverPlan& plan);

// Where a book's cover is drawn from at this size.
void coverPath(const BookOrbitHomeBook& book, int width, int height, char* out, size_t outSize);

// The server's reading minutes per day, read in place.
class YearReader {
 public:
  YearReader();
  ~YearReader();
  YearReader(const YearReader&) = delete;
  YearReader& operator=(const YearReader&) = delete;

  // 0 when the day is out of the snapshot's window.
  uint16_t minutes(uint32_t dayIndex);

 private:
  HalFile file;
  uint32_t firstDay = 0;
  uint16_t dayCount = 0;
};

}  // namespace BookOrbitHomeStore
