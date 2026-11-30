#pragma once

// Series lookups over the Library index (CLX1): where a book sits in its series, and the
// book after it. Binary search over the index's SeriesAsc order, whose key is the folded
// series name, a NUL, then the big-endian position (see LibraryBuilder), so a lookup reads
// about log2(books) records.

#include <cstdint>
#include <string>

#include "LibraryIndexFile.h"

namespace library {

// "3", "2.5" or " 4 " as the index stores it: IEEE-754 bits with the sign half flipped, so
// the u32 order is the numeric one. CLIX_UNKNOWN_SERIES_POSITION for anything else.
uint32_t parseSeriesPosition(const std::string& text);

struct SeriesBook {
  std::string path;
  std::string title;
  std::string series;
  uint32_t position = 0;
};

// The book at path in the index, with its series (empty when it has none). False when the
// index does not hold it.
bool findSeriesOf(LibraryIndexFile& index, const std::string& path, SeriesBook& out);

// The first book of `series` after `position` in the index's series order: a later number,
// or the same series without a number after the numbered ones. Books at the same position
// (another copy, an omnibus) are passed over. False when the series has none after it.
bool findNextInSeries(LibraryIndexFile& index, const std::string& series, uint32_t position, SeriesBook& out);

}  // namespace library
