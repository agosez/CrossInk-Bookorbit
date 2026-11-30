#pragma once

#include <cstdint>
#include <string>

// Where a finished book's series goes next, for the end-of-book screen: the Library index
// first (library::LibrarySeries), the book's own OPF when the index does not know it.
namespace SeriesNextFinder {

struct Result {
  std::string series;       // empty: the book is in no series
  std::string seriesIndex;  // the book's number in it, as text ("3", "2.5"); may be empty
  std::string nextPath;     // the next book on the card; empty when there is none
  std::string nextTitle;
};

Result find(const std::string& bookPath);

}  // namespace SeriesNextFinder
