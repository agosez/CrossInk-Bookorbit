#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

/**
 * The catalog books the user chose not to download when a sync of all books offered them, as
 * books in progress on another device: /.crosspoint/bookorbit_skipped.bin. They are not
 * offered again, nor downloaded when Books Read Elsewhere is set to Download; the catalog
 * still has them.
 *
 * Same crash-safe file pattern as the sync files (SyncFiles): docs/file-formats.md.
 */
namespace BookOrbitSkippedBooks {

// A list that reaches it drops its oldest entry.
constexpr size_t MAX_BOOKS = 64;

void add(int64_t bookId);
// The skipped books' catalog ids, oldest first. Empty when the list is missing or unreadable.
std::vector<int64_t> all();

}  // namespace BookOrbitSkippedBooks
