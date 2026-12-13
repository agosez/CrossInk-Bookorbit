#pragma once

#include <cstddef>
#include <string>
#include <vector>

/**
 * The EPUBs whose reading data changed on this device since their last BookOrbit sync:
 * /.crosspoint/bookorbit_changed.bin. A sync of all books starts from this list instead of
 * opening every book on the card.
 *
 * Fed where the device records a change: SyncPending::mark() (the reader's progress and
 * reading stats, highlights, a book marked finished) and the bookmark store. Upstream's own
 * list cannot serve: it records nothing without a KOReader sync account, and its uploads
 * clear it. A book leaves this list once a BookOrbit sync has left nothing of it to send
 * (BookOrbitSyncEngine), and follows an in-app move or delete as SyncPending's entries do.
 *
 * Same crash-safe file pattern as the sync files (SyncFiles): docs/file-formats.md.
 */
namespace BookOrbitChangeJournal {

// A list that reaches it drops its oldest entry: a book changed that long ago was most likely
// synced since as the open book.
constexpr size_t MAX_BOOKS = 64;

// Adds an EPUB to the list; other formats are not synced to BookOrbit. A book already listed
// costs one read of the small file, and the caller's own session marker usually spares that.
void note(const std::string& bookPath);
// The book's sync left nothing of it to send.
void forget(const std::string& bookPath);
// An in-app move or rename, and an in-app delete.
void renamePath(const std::string& from, const std::string& to);
void removePath(const std::string& bookPath);

// The listed books, oldest first. Empty when the list is missing or unreadable.
std::vector<std::string> books();

}  // namespace BookOrbitChangeJournal
