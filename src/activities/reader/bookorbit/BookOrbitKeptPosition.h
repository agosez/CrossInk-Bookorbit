#pragma once

#include <KOReaderSyncClient.h>

#include <memory>
#include <string>

class Epub;
class GfxRenderer;

/**
 * The BookOrbit position of a book on the card that was read on another device and never
 * opened on this one: <book state dir>/bookorbit_kept.bin. A sync of all books
 * (BookOrbitLibrarySync) keeps it without opening the book, which would mean building its
 * cache. The book's first opening starts there: with no position of its own, it has
 * nothing to lose.
 *
 * Same crash-safe file pattern as the sync files (SyncFiles): docs/file-formats.md.
 */
namespace BookOrbitKeptPosition {

// Replaces what was kept: progress holds the server's position, date and device.
bool keep(const std::string& bookStateDir, const KOReaderProgress& progress);
// The date of what is kept, 0 when nothing is.
int64_t keptAt(const std::string& bookStateDir);

// For a book opened with no saved position: saves what was kept as its position, recorded
// as synced, and forgets it. False when nothing was kept, or it cannot be placed in this
// book; the book then opens as it would have.
bool applyOnFirstOpen(const std::shared_ptr<Epub>& epub, GfxRenderer& renderer);

}  // namespace BookOrbitKeptPosition
