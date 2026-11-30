#include "SeriesNextFinder.h"

#include <Epub.h>
#include <HalStorage.h>
#include <LibraryBuilder.h>
#include <LibraryFormat.h>
#include <LibraryIndexFile.h>
#include <LibrarySeries.h>
#include <Logging.h>

#include <cstdio>
#include <cstring>

namespace SeriesNextFinder {
namespace {
// The index's u32 position back to the number it was parsed from.
std::string positionText(const uint32_t position) {
  if (position == library::CLIX_UNKNOWN_SERIES_POSITION) return {};
  const uint32_t bits = position & 0x80000000u ? position ^ 0x80000000u : ~position;
  float value = 0;
  static_assert(sizeof(bits) == sizeof(value), "series position needs a 32-bit float");
  memcpy(&value, &bits, sizeof(value));
  char text[16];
  snprintf(text, sizeof(text), "%g", static_cast<double>(value));
  return text;
}
}  // namespace

Result find(const std::string& bookPath) {
  Result result;
  library::LibraryIndexFile index;
  const bool indexed = Storage.exists(library::libraryIndexPath()) && index.open(library::libraryIndexPath());
  uint32_t position = library::CLIX_UNKNOWN_SERIES_POSITION;

  library::SeriesBook book;
  if (indexed && library::findSeriesOf(index, bookPath, book)) {
    result.series = book.series;
    position = book.position;
    result.seriesIndex = positionText(position);
  } else {
    // Not in the index (copied since its last build): the book says itself.
    Epub epub(bookPath, "/.crosspoint");
    Epub::SyncMetadata metadata;
    if (epub.loadSyncMetadata(metadata)) {
      result.series = metadata.series;
      result.seriesIndex = metadata.seriesIndex;
      position = library::parseSeriesPosition(metadata.seriesIndex);
    }
  }
  if (result.series.empty()) return result;

  library::SeriesBook next;
  if (indexed && library::findNextInSeries(index, result.series, position, next) && next.path != bookPath &&
      Storage.exists(next.path.c_str())) {
    result.nextPath = next.path;
    result.nextTitle = next.title;
  }
  LOG_INF("SERIES", "%s: series \"%s\" #%s, next on the card: %s", bookPath.c_str(), result.series.c_str(),
          result.seriesIndex.c_str(), result.nextPath.empty() ? "none" : result.nextPath.c_str());
  return result;
}

}  // namespace SeriesNextFinder
