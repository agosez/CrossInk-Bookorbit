#pragma once

#include <strings.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

// Book ratings (spec Phase O1). The end-of-book screen, and Rate Book in the Library's and
// the file browser's book menu, rate a book from half a star to 5 stars, in half steps as
// BookOrbit keeps them (3.11 stores 0.5 to 5; it refuses quarters); the rating is saved on the
// card at once and sent to BookOrbit (PUT /plugin/catalog/books/:bookId/rating) straight away
// when Wi-Fi is on, otherwise by the next sleep sync. The sleep sync also brings BookOrbit's
// ratings of the books on the card down (POST /plugin/book-states), so the lists and the end
// screen show a book already rated there.
//
// /.crosspoint/book_ratings.txt, one line per book:
// "<hash> <stars> <pending> <bookId>[ <pathHash>]\n". hash is the book's KOReader partial MD5
// (32 hex digits), the identity BookOrbit matches, so a rating follows the book when it moves
// (Move Finished Books to /Read/). stars is 0 to 5, written "4" or "4.5" (0: no rating; the
// format also reads quarters, "4.25"), pending is 1 until BookOrbit has it, bookId is
// BookOrbit's id (0 until known). pathHash (16 hex digits, left
// out while unknown) is the 64-bit FNV-1a hash of the book's path, the Library index's own
// key, so a list finds a row's stars without hashing the book; the sleep sync follows a book
// that moved. The newest line is last; past MAX_ENTRIES the oldest sent ones go first.
namespace BookRatings {

constexpr char PATH[] = "/.crosspoint/book_ratings.txt";
constexpr size_t HASH_LENGTH = 32;
// Every book rated here or in BookOrbit that is on the card: ~28 KB at most, on the PSRAM
// boards only (CROSSINK_APP_BOOK_RATINGS).
constexpr size_t MAX_ENTRIES = 512;
constexpr uint8_t MAX_STARS = 5;
// Ratings are kept in quarter stars: 0 (no rating) to 20 (5 stars).
constexpr uint8_t QUARTERS_PER_STAR = 4;
constexpr uint8_t MAX_QUARTERS = MAX_STARS * QUARTERS_PER_STAR;
// The pickers' step, in quarters: half a star, the finest rating BookOrbit keeps.
constexpr uint8_t STEP_QUARTERS = 2;
// The longest stars text, "4.75".
constexpr size_t STARS_TEXT_LENGTH = 4;
constexpr size_t PATH_HASH_LENGTH = 16;
// The longest line serializeLine() writes: hash, three spaces, the stars, one flag, a signed
// 64-bit id (20 characters), a space and the path hash, and the newline, plus its terminator.
constexpr size_t MAX_LINE_LENGTH = HASH_LENGTH + 3 + STARS_TEXT_LENGTH + 1 + 20 + 1 + PATH_HASH_LENGTH + 1;

struct Entry {
  char hash[HASH_LENGTH + 1] = {};
  uint8_t quarters = 0;  // quarter stars, 0 to MAX_QUARTERS
  bool pending = false;
  int64_t bookId = 0;
  uint64_t pathHash = 0;  // 0: not known yet
};

// Every rating on the card. ~28 KB: callers allocate it (makeUniqueNoThrow), never on a stack.
struct Table {
  std::array<Entry, MAX_ENTRIES> entries{};
  size_t count = 0;
};

inline bool isHash(const char* text, const size_t length) {
  if (text == nullptr || length != HASH_LENGTH) return false;
  for (size_t i = 0; i < length; ++i) {
    const char c = text[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return false;
  }
  return true;
}

// The whole stars BookOrbit's reader API gives for a rating: it keeps half stars, but its
// book-states list and book details round half up (4.5 is 5).
inline uint8_t roundedStars(const uint8_t quarters) {
  return static_cast<uint8_t>((quarters + QUARTERS_PER_STAR / 2) / QUARTERS_PER_STAR);
}

// A rating from BookOrbit (a number of stars, maybe fractional) to the nearest quarter star.
inline uint8_t quartersFromRating(const float rating) {
  if (!(rating > 0.0f)) return 0;  // also NaN
  if (rating >= MAX_STARS) return MAX_QUARTERS;
  return static_cast<uint8_t>(rating * QUARTERS_PER_STAR + 0.5f);
}

// The rating BookOrbit can take: to the nearest half star, a quarter rounding up.
inline uint8_t sendableQuarters(const uint8_t quarters) {
  const unsigned halves = (quarters + 1u) / 2u;
  return static_cast<uint8_t>(halves * 2u > MAX_QUARTERS ? MAX_QUARTERS : halves * 2u);
}

// "4", "4.25", "4.5" or "4.75" (into a buffer of at least STARS_TEXT_LENGTH + 1). Returns
// `out`, or "" when the buffer is too small.
inline const char* formatStars(const uint8_t quarters, char* out, const size_t size) {
  static constexpr const char* FRACTIONS[QUARTERS_PER_STAR] = {"", ".25", ".5", ".75"};
  if (out == nullptr || size < STARS_TEXT_LENGTH + 1) return "";
  snprintf(out, size, "%u%s", static_cast<unsigned>(quarters / QUARTERS_PER_STAR),
           FRACTIONS[quarters % QUARTERS_PER_STAR]);
  return out;
}

// The stars text formatStars() writes, between begin and end. False when malformed.
inline bool parseStars(const char* begin, const char* end, uint8_t& quarters) {
  if (begin == nullptr || end <= begin || *begin < '0' || *begin > '0' + MAX_STARS) return false;
  uint8_t value = static_cast<uint8_t>((*begin - '0') * QUARTERS_PER_STAR);
  const size_t fraction = static_cast<size_t>(end - begin - 1);
  if (fraction > 0) {
    const char* dot = begin + 1;
    const auto is = [&](const char* text) {
      const size_t length = strlen(text);
      return fraction == length && memcmp(dot, text, length) == 0;
    };
    if (is(".25")) {
      value += 1;
    } else if (is(".5") || is(".50")) {
      value += 2;
    } else if (is(".75")) {
      value += 3;
    } else if (!is(".0") && !is(".00")) {
      return false;
    }
  }
  if (value > MAX_QUARTERS) return false;
  quarters = value;
  return true;
}

// One line, without its newline (a trailing '\r' is tolerated). False when malformed.
inline bool parseLine(const char* begin, const char* end, Entry& out) {
  if (begin == nullptr || end < begin) return false;
  if (end > begin && end[-1] == '\r') --end;
  const size_t length = static_cast<size_t>(end - begin);
  // hash, space, stars, space, flag, space, at least one id digit
  if (length < HASH_LENGTH + 6 || length >= MAX_LINE_LENGTH) return false;
  if (!isHash(begin, HASH_LENGTH) || begin[HASH_LENGTH] != ' ') return false;
  const char* starsBegin = begin + HASH_LENGTH + 1;
  const char* starsEnd = static_cast<const char*>(memchr(starsBegin, ' ', static_cast<size_t>(end - starsBegin)));
  uint8_t quarters = 0;
  if (starsEnd == nullptr || !parseStars(starsBegin, starsEnd, quarters)) return false;
  // flag, space, at least one id digit
  if (end - starsEnd < 4) return false;
  const char flag = starsEnd[1];
  if ((flag != '0' && flag != '1') || starsEnd[2] != ' ') return false;
  char id[24] = {};
  const char* idBegin = starsEnd + 3;
  // An optional path hash follows the id after one more space.
  const char* idEnd = static_cast<const char*>(memchr(idBegin, ' ', static_cast<size_t>(end - idBegin)));
  uint64_t pathHash = 0;
  if (idEnd != nullptr) {
    const char* hex = idEnd + 1;
    if (static_cast<size_t>(end - hex) != PATH_HASH_LENGTH) return false;
    for (size_t i = 0; i < PATH_HASH_LENGTH; ++i) {
      const char c = hex[i];
      uint64_t digit = 0;
      if (c >= '0' && c <= '9') {
        digit = static_cast<uint64_t>(c - '0');
      } else if (c >= 'a' && c <= 'f') {
        digit = static_cast<uint64_t>(c - 'a' + 10);
      } else if (c >= 'A' && c <= 'F') {
        digit = static_cast<uint64_t>(c - 'A' + 10);
      } else {
        return false;
      }
      pathHash = (pathHash << 4) | digit;
    }
  } else {
    idEnd = end;
  }
  const size_t idLength = static_cast<size_t>(idEnd - idBegin);
  if (idLength == 0 || idLength >= sizeof(id)) return false;
  memcpy(id, idBegin, idLength);
  for (size_t i = 0; i < idLength; ++i) {
    if (id[i] < '0' || id[i] > '9') return false;
  }
  memcpy(out.hash, begin, HASH_LENGTH);
  out.hash[HASH_LENGTH] = '\0';
  out.quarters = quarters;
  out.pending = flag == '1';
  out.bookId = static_cast<int64_t>(strtoll(id, nullptr, 10));
  out.pathHash = pathHash;
  return true;
}

// The file's text, line by line. Malformed lines and lines past MAX_ENTRIES are skipped.
inline void parse(const char* text, const size_t length, Table& out) {
  out.count = 0;
  if (text == nullptr) return;
  const char* cursor = text;
  const char* end = text + length;
  while (cursor < end && out.count < MAX_ENTRIES) {
    const char* newline = static_cast<const char*>(memchr(cursor, '\n', static_cast<size_t>(end - cursor)));
    const char* lineEnd = newline ? newline : end;
    if (parseLine(cursor, lineEnd, out.entries[out.count])) ++out.count;
    cursor = newline ? newline + 1 : end;
  }
}

// One entry's line, newline included. Returns its length, 0 when it does not fit.
inline size_t serializeLine(const Entry& entry, char* buffer, const size_t size) {
  if (buffer == nullptr || size < MAX_LINE_LENGTH || !isHash(entry.hash, strnlen(entry.hash, HASH_LENGTH + 1)) ||
      entry.quarters > MAX_QUARTERS || entry.bookId < 0) {
    return 0;
  }
  char stars[STARS_TEXT_LENGTH + 1];
  formatStars(entry.quarters, stars, sizeof(stars));
  const unsigned flag = entry.pending ? 1u : 0u;
  const int written =
      entry.pathHash == 0
          ? snprintf(buffer, size, "%s %s %u %lld\n", entry.hash, stars, flag, static_cast<long long>(entry.bookId))
          : snprintf(buffer, size, "%s %s %u %lld %016llx\n", entry.hash, stars, flag,
                     static_cast<long long>(entry.bookId), static_cast<unsigned long long>(entry.pathHash));
  return written > 0 && static_cast<size_t>(written) < size ? static_cast<size_t>(written) : 0;
}

// The entry for `hash`, or -1. Hashes compare without case.
inline int find(const Table& table, const char* hash) {
  if (hash == nullptr) return -1;
  for (size_t i = 0; i < table.count; ++i) {
    if (strncasecmp(table.entries[i].hash, hash, HASH_LENGTH + 1) == 0) return static_cast<int>(i);
  }
  return -1;
}

// Moves entry `index` to the end, the newest place.
inline void moveToEnd(Table& table, const size_t index) {
  if (index + 1 >= table.count) return;
  const Entry moved = table.entries[index];
  for (size_t i = index; i + 1 < table.count; ++i) table.entries[i] = table.entries[i + 1];
  table.entries[table.count - 1] = moved;
}

// A free slot at the end: when the table is full, the oldest entry BookOrbit already has
// goes, or the oldest of all when every one still waits to be sent.
inline Entry& appendSlot(Table& table) {
  if (table.count == MAX_ENTRIES) {
    size_t drop = 0;
    for (size_t i = 0; i < table.count; ++i) {
      if (!table.entries[i].pending) {
        drop = i;
        break;
      }
    }
    for (size_t i = drop; i + 1 < table.count; ++i) table.entries[i] = table.entries[i + 1];
    --table.count;
  }
  table.entries[table.count] = Entry{};
  return table.entries[table.count++];
}

// The reader rated the book (in quarter stars): newest, waiting for BookOrbit. A known bookId
// or path hash is kept when the caller has none. False when `hash` is not a hash or
// `quarters` is out of range.
inline bool rate(Table& table, const char* hash, const uint8_t quarters, const int64_t bookId,
                 const uint64_t pathHash = 0) {
  if (hash == nullptr || !isHash(hash, strnlen(hash, HASH_LENGTH + 1)) || quarters > MAX_QUARTERS) return false;
  const int found = find(table, hash);
  int64_t keptId = bookId;
  uint64_t keptPath = pathHash;
  if (found >= 0) {
    if (keptId == 0) keptId = table.entries[found].bookId;
    if (keptPath == 0) keptPath = table.entries[found].pathHash;
    moveToEnd(table, static_cast<size_t>(found));
  }
  Entry& entry = found >= 0 ? table.entries[table.count - 1] : appendSlot(table);
  memcpy(entry.hash, hash, HASH_LENGTH);
  entry.hash[HASH_LENGTH] = '\0';
  entry.quarters = quarters;
  entry.pending = true;
  entry.bookId = keptId;
  entry.pathHash = keptPath;
  return true;
}

// BookOrbit's rating for the book, in quarter stars (0: none). A rating still waiting to be
// sent is newer and stays; otherwise the server's wins. A book with no entry gets one only
// when it is rated there. A known path hash is recorded either way. True when the table
// changed.
inline bool takeServerRating(Table& table, const char* hash, const int64_t bookId, const uint8_t quarters,
                             const uint64_t pathHash = 0) {
  if (hash == nullptr || !isHash(hash, strnlen(hash, HASH_LENGTH + 1)) || quarters > MAX_QUARTERS) return false;
  const int found = find(table, hash);
  if (found < 0) {
    if (quarters == 0) return false;
    Entry& entry = appendSlot(table);
    memcpy(entry.hash, hash, HASH_LENGTH);
    entry.hash[HASH_LENGTH] = '\0';
    entry.quarters = quarters;
    entry.pending = false;
    entry.bookId = bookId;
    entry.pathHash = pathHash;
    return true;
  }
  Entry& entry = table.entries[found];
  const bool pathChanged = pathHash != 0 && entry.pathHash != pathHash;
  if (pathChanged) entry.pathHash = pathHash;
  if (entry.pending) return pathChanged;
  const bool changed = pathChanged || entry.quarters != quarters || (bookId != 0 && entry.bookId != bookId);
  entry.quarters = quarters;
  if (bookId != 0) entry.bookId = bookId;
  return changed;
}

// BookOrbit's rating for the book as its reader API gives it (book-states, book details),
// in quarter stars: whole stars, rounded half up, though BookOrbit keeps half stars. A
// rating on the card that rounds to the same stars stays as it is: it is the exact one (a
// half star given here). A fraction from the server is exact and taken as it is. A rating
// still waiting to be sent stays. True when the table changed.
inline bool takeServerQuarters(Table& table, const char* hash, const int64_t bookId, const uint8_t quarters,
                               const uint64_t pathHash = 0) {
  if (hash == nullptr || !isHash(hash, strnlen(hash, HASH_LENGTH + 1)) || quarters > MAX_QUARTERS) return false;
  const int found = find(table, hash);
  if (found >= 0 && quarters % QUARTERS_PER_STAR == 0) {
    Entry& entry = table.entries[found];
    if (entry.pending || roundedStars(entry.quarters) == quarters / QUARTERS_PER_STAR) {
      const bool pathChanged = pathHash != 0 && entry.pathHash != pathHash;
      const bool idChanged = !entry.pending && bookId != 0 && entry.bookId != bookId;
      if (pathChanged) entry.pathHash = pathHash;
      if (idChanged) entry.bookId = bookId;
      return pathChanged || idChanged;
    }
  }
  return takeServerRating(table, hash, bookId, quarters, pathHash);
}

// The rating a list shows for the book at this path hash, in quarter stars (0: none, or not
// rated).
inline uint8_t quartersForPath(const Table& table, const uint64_t pathHash) {
  if (pathHash == 0) return 0;
  // Newest first: a book replaced at the same path keeps its old entry until it ages out.
  for (size_t i = table.count; i > 0; --i) {
    if (table.entries[i - 1].pathHash == pathHash) return table.entries[i - 1].quarters;
  }
  return 0;
}

// The star pickers: a press adds or takes away half a star (STEP_QUARTERS); `whole` (a held
// button) goes to the next whole star that way. Always within 0 to 5 stars.
inline uint8_t stepQuarters(const uint8_t quarters, const bool more, const bool whole = false) {
  int next;
  if (whole) {
    const int star = quarters / QUARTERS_PER_STAR;
    next = more ? (star + 1) * QUARTERS_PER_STAR
                : (quarters % QUARTERS_PER_STAR != 0 ? star : star - 1) * QUARTERS_PER_STAR;
  } else {
    // From a quarter (an older rating), to the half star that way.
    const int half = quarters / STEP_QUARTERS * STEP_QUARTERS;
    next = more ? half + STEP_QUARTERS : (half == quarters ? half - STEP_QUARTERS : half);
  }
  if (next < 0) return 0;
  return next > MAX_QUARTERS ? MAX_QUARTERS : static_cast<uint8_t>(next);
}

// Built only under CROSSINK_APP_BOOK_RATINGS (BookRatings.cpp).
// The rating on the card for this book, in quarter stars (0: none).
uint8_t savedQuarters(const std::string& hash);
// Saves the reader's rating (in quarter stars) for the book at `path` and, when Wi-Fi is
// already connected, sends it at once. False when it could not be saved.
bool saveQuarters(const std::string& hash, const std::string& path, uint8_t quarters);
// The path hash a list looks a book up by (the Library index's key for the path).
uint64_t pathHashOf(const std::string& path);

// Every rated book's stars by path hash, for a list screen: loaded once when the screen
// opens (and again after a rating changes), so drawing a row reads nothing from the card.
// A book with no rating reads as 0: the list shows it five empty stars.
class ListStars {
 public:
  void reload();
  void clear() {
    table.reset();
    shown = 0;
  }
  // False when no book on the card is rated: the lookups then skip the table.
  bool any() const { return shown > 0; }
  uint8_t quartersFor(const uint64_t pathHash) const {
    return any() ? BookRatings::quartersForPath(*table, pathHash) : 0;
  }
  uint8_t quartersForBook(const std::string& path) const { return any() ? quartersFor(pathHashOf(path)) : 0; }

 private:
  std::unique_ptr<Table> table;
  size_t shown = 0;
};

// A book moved on the card (Move Finished Books, the device scan filing it, a rename): its
// stars and its known hash follow it to the new path.
void relocate(const std::string& oldPath, const std::string& newPath);

// The sleep sync's offline step, before Wi-Fi: hashes the Library's EPUBs that it has not
// hashed yet (a bounded number per sync), so the online step can ask BookOrbit about them.
// `stop` (or nullptr) ends it between books.
void prepareSync(bool (*stop)());
// The sleep sync's step, on its Wi-Fi: sends every rating still waiting, then brings
// BookOrbit's ratings of the books on the card down (and the open book's, by its id, when
// that fails). `stop` (or nullptr) ends it between requests.
void syncWithBookOrbit(const std::string& openBookPath, bool (*stop)());

}  // namespace BookRatings
