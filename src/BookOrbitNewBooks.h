#pragma once

#include <cstddef>
#include <cstdint>

/**
 * The books the sleep sync downloaded to the card (Download Missing Books), newest first,
 * for the BookOrbit Home's "Just downloaded" shelf. Kept in
 * /.crosspoint/bookorbit_new_books.bin (docs/file-formats.md). Opening a book leaves it on
 * the list; newer downloads push the oldest off.
 */
namespace BookOrbitNewBooks {

constexpr int MAX_BOOKS = 8;

struct Entry {
  int32_t id = 0;
  char title[46] = {};
};

// Puts the book first, once.
void add(int32_t bookId, const char* title);

// The list, newest first: how many of out's MAX_BOOKS entries are filled.
int load(Entry (&out)[MAX_BOOKS]);

}  // namespace BookOrbitNewBooks
