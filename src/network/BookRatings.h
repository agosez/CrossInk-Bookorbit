#pragma once

#include <strings.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

// Book ratings (spec Phase O1). The end-of-book screen rates a book from 1 to 5 stars; the
// rating is saved on the card at once and sent to BookOrbit (PUT
// /plugin/catalog/books/:bookId/rating) straight away when Wi-Fi is on, otherwise by the next
// sleep sync. The sleep sync also brings the open book's BookOrbit rating down, so the end
// screen shows a book already rated there.
//
// /.crosspoint/book_ratings.txt, one line per book: "<hash> <stars> <pending> <bookId>\n".
// hash is the book's KOReader partial MD5 (32 hex digits), the identity BookOrbit matches, so
// a rating follows the book when it moves (Move Finished Books to /Read/). stars is 0 to 5
// (0: no rating), pending is 1 until BookOrbit has it, bookId is BookOrbit's id (0 until
// known). The newest line is last; past MAX_ENTRIES the oldest sent ones go first.
namespace BookRatings {

constexpr char PATH[] = "/.crosspoint/book_ratings.txt";
constexpr size_t HASH_LENGTH = 32;
constexpr size_t MAX_ENTRIES = 64;
constexpr uint8_t MAX_STARS = 5;
// The longest line serializeLine() writes: hash, three spaces, one digit, one flag, a signed
// 64-bit id (20 characters) and the newline, plus its terminator.
constexpr size_t MAX_LINE_LENGTH = HASH_LENGTH + 3 + 1 + 1 + 20 + 1;

struct Entry {
  char hash[HASH_LENGTH + 1] = {};
  uint8_t stars = 0;
  bool pending = false;
  int64_t bookId = 0;
};

// Every rating on the card. ~3 KB: callers allocate it (makeUniqueNoThrow), never on a stack.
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

// One line, without its newline (a trailing '\r' is tolerated). False when malformed.
inline bool parseLine(const char* begin, const char* end, Entry& out) {
  if (begin == nullptr || end < begin) return false;
  if (end > begin && end[-1] == '\r') --end;
  const size_t length = static_cast<size_t>(end - begin);
  // hash, space, stars, space, flag, space, at least one id digit
  if (length < HASH_LENGTH + 6 || length >= MAX_LINE_LENGTH) return false;
  if (!isHash(begin, HASH_LENGTH) || begin[HASH_LENGTH] != ' ') return false;
  const char stars = begin[HASH_LENGTH + 1];
  const char flag = begin[HASH_LENGTH + 3];
  if (stars < '0' || stars > '0' + MAX_STARS || begin[HASH_LENGTH + 2] != ' ') return false;
  if ((flag != '0' && flag != '1') || begin[HASH_LENGTH + 4] != ' ') return false;
  char id[24] = {};
  const size_t idLength = length - (HASH_LENGTH + 5);
  if (idLength == 0 || idLength >= sizeof(id)) return false;
  memcpy(id, begin + HASH_LENGTH + 5, idLength);
  for (size_t i = 0; i < idLength; ++i) {
    if (id[i] < '0' || id[i] > '9') return false;
  }
  memcpy(out.hash, begin, HASH_LENGTH);
  out.hash[HASH_LENGTH] = '\0';
  out.stars = static_cast<uint8_t>(stars - '0');
  out.pending = flag == '1';
  out.bookId = static_cast<int64_t>(strtoll(id, nullptr, 10));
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
      entry.stars > MAX_STARS || entry.bookId < 0) {
    return 0;
  }
  const int written = snprintf(buffer, size, "%s %u %u %lld\n", entry.hash, static_cast<unsigned>(entry.stars),
                               entry.pending ? 1u : 0u, static_cast<long long>(entry.bookId));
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

// The reader rated the book: newest, waiting for BookOrbit. A known bookId is kept when the
// caller has none. False when `hash` is not a hash or `stars` is out of range.
inline bool rate(Table& table, const char* hash, const uint8_t stars, const int64_t bookId) {
  if (hash == nullptr || !isHash(hash, strnlen(hash, HASH_LENGTH + 1)) || stars > MAX_STARS) return false;
  const int found = find(table, hash);
  int64_t keptId = bookId;
  if (found >= 0) {
    if (keptId == 0) keptId = table.entries[found].bookId;
    moveToEnd(table, static_cast<size_t>(found));
  }
  Entry& entry = found >= 0 ? table.entries[table.count - 1] : appendSlot(table);
  memcpy(entry.hash, hash, HASH_LENGTH);
  entry.hash[HASH_LENGTH] = '\0';
  entry.stars = stars;
  entry.pending = true;
  entry.bookId = keptId;
  return true;
}

// BookOrbit's rating for the book (0: none). A rating still waiting to be sent is newer and
// stays; otherwise the server's wins. A book with no entry gets one only when it is rated
// there. True when the table changed.
inline bool takeServerRating(Table& table, const char* hash, const int64_t bookId, const uint8_t stars) {
  if (hash == nullptr || !isHash(hash, strnlen(hash, HASH_LENGTH + 1)) || stars > MAX_STARS) return false;
  const int found = find(table, hash);
  if (found < 0) {
    if (stars == 0) return false;
    Entry& entry = appendSlot(table);
    memcpy(entry.hash, hash, HASH_LENGTH);
    entry.hash[HASH_LENGTH] = '\0';
    entry.stars = stars;
    entry.pending = false;
    entry.bookId = bookId;
    return true;
  }
  Entry& entry = table.entries[found];
  if (entry.pending) return false;
  const bool changed = entry.stars != stars || (bookId != 0 && entry.bookId != bookId);
  entry.stars = stars;
  if (bookId != 0) entry.bookId = bookId;
  return changed;
}

// The end screen's star row: Right adds a star, Left takes one away, both within 0 to 5.
inline uint8_t stepStars(const uint8_t stars, const bool more) {
  if (more) return stars >= MAX_STARS ? MAX_STARS : static_cast<uint8_t>(stars + 1);
  return stars == 0 ? 0 : static_cast<uint8_t>(stars - 1);
}

// Built only under CROSSINK_APP_BOOK_RATINGS (BookRatings.cpp).
// The rating on the card for this book (0: none).
uint8_t savedStars(const std::string& hash);
// Saves the reader's rating for the book at `path` and, when Wi-Fi is already connected,
// sends it at once. False when it could not be saved.
bool saveStars(const std::string& hash, const std::string& path, uint8_t stars);
// The sleep sync's step, on its Wi-Fi: sends every rating still waiting, then brings the
// open book's BookOrbit rating down. `stop` (or nullptr) ends it between requests.
void syncWithBookOrbit(const std::string& openBookPath, bool (*stop)());

}  // namespace BookRatings
