#pragma once

#include <cstddef>
#include <cstdint>

/**
 * The books the sleep sync downloaded to the card (Download Missing Books), for the
 * BookOrbit Home's "Just downloaded" shelf. Kept in /.crosspoint/bookorbit_new_books.bin
 * (docs/file-formats.md). Ordered by when each book was added to BookOrbit, newest first,
 * not by when it came down: Download Missing Books works through the library newest first,
 * so a long backlog of older books must not push the books just added to the library off
 * the shelf. Opening a book leaves it on the list.
 */
namespace BookOrbitNewBooks {

constexpr int MAX_BOOKS = 8;

struct Entry {
  int32_t id = 0;
  uint32_t addedAt = 0;  // when BookOrbit added the book, UTC epoch seconds; 0 unknown
  char title[46] = {};
};

// Where `entry` goes in `list` (count entries, newest first): before the first book added
// earlier, after the books added at the same moment (the catalog lists a tie in the order
// the downloads follow, so they keep it). An earlier copy of the same book is dropped.
// Returns the new count, at most MAX_BOOKS: a book no newer than a full list's oldest one
// stays off it.
inline int place(Entry (&list)[MAX_BOOKS], int count, const Entry& entry) {
  if (count < 0) count = 0;
  if (count > MAX_BOOKS) count = MAX_BOOKS;
  int kept = 0;
  for (int i = 0; i < count; i++) {
    if (list[i].id != entry.id) list[kept++] = list[i];
  }
  int at = 0;
  while (at < kept && list[at].addedAt >= entry.addedAt) at++;
  if (at >= MAX_BOOKS) return kept;
  const int moved = (kept < MAX_BOOKS ? kept : MAX_BOOKS - 1) - at;
  for (int i = at + moved; i > at; i--) list[i] = list[i - 1];
  list[at] = entry;
  return at + moved + 1;
}

// Puts the book on the list in its place (see place()), once.
void add(int32_t bookId, const char* title, uint32_t addedAt);

// The list, newest first: how many of out's MAX_BOOKS entries are filled.
int load(Entry (&out)[MAX_BOOKS]);

}  // namespace BookOrbitNewBooks
