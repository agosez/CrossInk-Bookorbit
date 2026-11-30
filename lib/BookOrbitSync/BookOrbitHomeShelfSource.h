#pragma once

#include <cstdint>
#include <cstring>

#include "AppCapabilities.h"

// What a shelf of the BookOrbit Home's Library page lists. Saved as a number in
// bookorbit.json and on the SD card, so values are only ever appended.
enum class BookOrbitHomeShelfKind : uint8_t {
  DISCOVER = 0,        // the dashboard's random draw
  RECENTLY_ADDED = 1,  // the catalog's newest books
  WANT_TO_READ = 2,    // the dashboard's want-to-read shelf
  COLLECTION = 3,      // one collection, by id
  SMART_SCOPE = 4,     // one SmartScope, by id
  NEW_ON_READER = 5,   // "Just downloaded": what the sleep sync downloaded (BookOrbitNewBooks)
};

constexpr int BOOKORBIT_HOME_SHELF_KIND_COUNT = 6;

// The kind a saved shelf lists on this board. Where Download Missing Books fills "Just
// downloaded", it stands in for "Recently added", which the picker no longer offers; the C3
// reads it back as "Recently added".
inline BookOrbitHomeShelfKind homeShelfKindOnThisBoard(const BookOrbitHomeShelfKind kind) {
#if CROSSINK_APP_NEW_BOOKS_SHELF
  if (kind == BookOrbitHomeShelfKind::RECENTLY_ADDED) return BookOrbitHomeShelfKind::NEW_ON_READER;
#else
  if (kind == BookOrbitHomeShelfKind::NEW_ON_READER) return BookOrbitHomeShelfKind::RECENTLY_ADDED;
#endif
  return kind;
}

// The kinds the shelf picker offers before the collections and SmartScopes, in its order.
#if CROSSINK_APP_NEW_BOOKS_SHELF
constexpr BookOrbitHomeShelfKind BOOKORBIT_HOME_BUILT_IN_SHELVES[] = {
    BookOrbitHomeShelfKind::DISCOVER, BookOrbitHomeShelfKind::NEW_ON_READER, BookOrbitHomeShelfKind::WANT_TO_READ};
#else
constexpr BookOrbitHomeShelfKind BOOKORBIT_HOME_BUILT_IN_SHELVES[] = {
    BookOrbitHomeShelfKind::DISCOVER, BookOrbitHomeShelfKind::RECENTLY_ADDED, BookOrbitHomeShelfKind::WANT_TO_READ};
#endif
constexpr int BOOKORBIT_HOME_BUILT_IN_SHELF_COUNT =
    static_cast<int>(sizeof(BOOKORBIT_HOME_BUILT_IN_SHELVES) / sizeof(BOOKORBIT_HOME_BUILT_IN_SHELVES[0]));

// Collections and SmartScopes are the server's own lists, picked by id.
constexpr bool isNamedHomeShelfKind(const BookOrbitHomeShelfKind kind) {
  return kind == BookOrbitHomeShelfKind::COLLECTION || kind == BookOrbitHomeShelfKind::SMART_SCOPE;
}

// Where a shelf's books come from. The shelf settings, each entry of the list they are
// picked from (/.crosspoint/bookorbit_home_shelves.bin) and the head of a Home snapshot
// shelf all hold one, so a choice is a plain copy.
struct BookOrbitHomeShelfSource {
  BookOrbitHomeShelfKind kind = BookOrbitHomeShelfKind::DISCOVER;
  char id[20] = {};    // the collection's or SmartScope's id; empty for the other kinds
  char name[46] = {};  // its name as the server gave it, shown until the next refresh

  // The same books, whatever the name says.
  bool sameAs(const BookOrbitHomeShelfSource& other) const { return kind == other.kind && strcmp(id, other.id) == 0; }
};
