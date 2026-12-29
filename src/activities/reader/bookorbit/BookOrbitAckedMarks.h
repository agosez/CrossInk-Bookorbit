#pragma once

#include <string>

/**
 * What the BookOrbit server has taken of a book's highlights and bookmarks:
 * <book state dir>/bookorbit_acked.bin holds the digest of each store as it was when a sync of
 * the book last sent all of it. The collection sync asks before it deletes a book: a store that
 * changed since then holds something only this reader has.
 *
 * Same crash-safe file pattern as the sync files (SyncFiles): docs/file-formats.md.
 */
namespace BookOrbitAckedMarks {

// After a book's exchange: the store of each kind that was sent whole is recorded as it is now.
void record(const std::string& documentHash, bool highlights, bool bookmarks);

// True when neither store holds anything record() has not seen. False when in doubt (a store
// being replaced, an unreadable file).
bool upToDate(const std::string& documentHash);

}  // namespace BookOrbitAckedMarks
