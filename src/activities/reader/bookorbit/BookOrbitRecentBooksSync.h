#pragma once

#include "AppCapabilities.h"

#if CROSSINK_APP_SYNC_RECENT_BOOKS

#include <string>

class GfxRenderer;

// Reading positions for the books nobody is syncing by hand: the recent books, behind the
// sleep screen, and a book about to open while Wi-Fi at Home is up. Each book's position
// goes the way of the newest save (BookOrbitSmartSync::decideNewestSave), with this
// device's save time from BookSaveTime. Only the position travels: highlights, bookmarks
// and reading stats stay with the open book's own sync.
//
// Wi-Fi must be up and the clock synced. Each call opens its own TLS session.
namespace BookOrbitRecentBooksSync {

// Books after the first this many recent ones wait for a later sleep.
constexpr int MAX_BOOKS = 10;

// The recent EPUBs on the card, newest first, skipping skipPath (the open book, which its
// own sync just covered). Stops between books once stop() is true; null never stops.
void syncRecentBooks(GfxRenderer& renderer, const std::string& skipPath, bool (*stop)());

// Before the book at path opens: takes the server's position when that save is the newer
// one, so the reader opens there. Never uploads: the next sleep sync does. True when the
// local position changed.
bool pullBeforeOpening(GfxRenderer& renderer, const std::string& path);

}  // namespace BookOrbitRecentBooksSync

#endif
