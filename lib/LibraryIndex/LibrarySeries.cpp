#include "LibrarySeries.h"

#include <Logging.h>

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>

#include "LibraryFormat.h"
#include "LibraryText.h"

namespace library {
namespace {
constexpr uint16_t NONE = 0xFFFF;

// The SeriesAsc key, as loadMetadataSegment builds it. Empty for a book with no series,
// which the order puts after every series.
void seriesKey(const std::string& series, const uint32_t position, std::string& out) {
  foldInto(series, out);
  if (out.empty()) return;
  const char suffix[] = {0, static_cast<char>(position >> 24), static_cast<char>(position >> 16),
                         static_cast<char>(position >> 8), static_cast<char>(position)};
  out.append(suffix, sizeof(suffix));
}

// key(row) <= target, where an empty key (no series) is after everything.
bool rowAtOrBefore(LibraryIndexFile& index, const uint16_t row, const std::string& target, std::string& scratch,
                   bool& ok) {
  ok = false;
  const uint16_t ordinal = index.ordinalForRow(SortOrder::SeriesAsc, row);
  ClixRecord record{};
  std::string series;
  uint32_t position = CLIX_UNKNOWN_SERIES_POSITION;
  if (ordinal == NONE || !index.readRecord(ordinal, record) || !index.readSeries(record, series) ||
      !index.readSeriesPosition(record, position)) {
    return false;
  }
  ok = true;
  seriesKey(series, position, scratch);
  if (scratch.empty()) return false;
  return scratch.compare(target) <= 0;
}

bool readBook(LibraryIndexFile& index, const uint16_t ordinal, SeriesBook& out) {
  ClixRecord record{};
  if (!index.readRecord(ordinal, record)) return false;
  std::string author;
  return index.readPath(record, out.path) && index.readDisplayText(record, out.title, author) &&
         index.readSeries(record, out.series) && index.readSeriesPosition(record, out.position);
}
}  // namespace

uint32_t parseSeriesPosition(const std::string& text) {
  static_assert(std::numeric_limits<float>::is_iec559, "series positions require IEEE-754 floats");
  if (text.empty()) return CLIX_UNKNOWN_SERIES_POSITION;
  char* end = nullptr;
  const float value = std::strtof(text.c_str(), &end);
  const bool parsed = end != text.c_str();
  while (std::isspace(static_cast<unsigned char>(*end))) ++end;
  if (!parsed || *end != '\0' || !std::isfinite(value)) return CLIX_UNKNOWN_SERIES_POSITION;
  uint32_t bits = 0;
  static_assert(sizeof(bits) == sizeof(value), "series position needs a 32-bit float");
  const float normalized = value == 0 ? 0 : value;  // -0 and +0 have the same order.
  memcpy(&bits, &normalized, sizeof(bits));
  return bits & 0x80000000u ? ~bits : bits ^ 0x80000000u;
}

bool findSeriesOf(LibraryIndexFile& index, const std::string& path, SeriesBook& out) {
  if (!index.isOpen()) return false;
  const BookIdentity identity{clixPathHash(path.data(), path.size()), 0};
  uint16_t row = NONE;
  if (!index.recentRowsFor(&identity, 1, &row) || row == NONE) return false;
  const uint16_t ordinal = index.ordinalForRow(SortOrder::RecentAsc, row);
  return ordinal != NONE && readBook(index, ordinal, out);
}

bool findNextInSeries(LibraryIndexFile& index, const std::string& series, const uint32_t position,
                      SeriesBook& out) {
  const uint16_t count = index.bookCount();
  std::string target;
  seriesKey(series, position, target);
  if (count == 0 || target.empty() || index.ordinalForRow(SortOrder::SeriesAsc, 0) == NONE) return false;
  const std::string folded = fold(series);

  // The first row whose key is after the target's.
  uint16_t low = 0;
  uint16_t high = count;
  std::string scratch;
  while (low < high) {
    const uint16_t middle = static_cast<uint16_t>(low + (high - low) / 2);
    bool ok = false;
    const bool before = rowAtOrBefore(index, middle, target, scratch, ok);
    if (!ok) {
      LOG_ERR("LIBSER", "Could not read series row %u", static_cast<unsigned>(middle));
      return false;
    }
    if (before) {
      low = static_cast<uint16_t>(middle + 1);
    } else {
      high = middle;
    }
  }
  if (low >= count) return false;
  const uint16_t ordinal = index.ordinalForRow(SortOrder::SeriesAsc, low);
  if (ordinal == NONE || !readBook(index, ordinal, out)) return false;
  return fold(out.series) == folded;
}

}  // namespace library
