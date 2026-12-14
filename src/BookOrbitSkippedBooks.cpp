#include "BookOrbitSkippedBooks.h"

#include <Logging.h>

#include <algorithm>

#include "sync/SyncFiles.h"

namespace BookOrbitSkippedBooks {
namespace {
constexpr const char* PATH = "/.crosspoint/bookorbit_skipped.bin";
constexpr uint8_t VERSION = 1;
}  // namespace

std::vector<int64_t> all() {
  std::vector<int64_t> ids;
  SyncFiles::Reader reader(PATH);
  bool missing = false;
  if (reader.open(&missing) == SyncFiles::Reader::Source::None) {
    if (!missing) LOG_ERR("BookOrbit", "Skipped books list unreadable; starting a new one");
    return ids;
  }
  uint8_t version = 0;
  if (!reader.pod(version) || version != VERSION) {
    LOG_ERR("BookOrbit", "Unknown skipped books list version %u", static_cast<unsigned>(version));
    return ids;
  }
  ids.reserve(MAX_BOOKS);
  int64_t id = 0;
  while (!reader.atEnd() && ids.size() < MAX_BOOKS && reader.pod(id)) ids.push_back(id);
  return ids;
}

void add(const int64_t bookId) {
  std::vector<int64_t> ids = all();
  if (std::find(ids.begin(), ids.end(), bookId) != ids.end()) return;
  if (ids.size() >= MAX_BOOKS) ids.erase(ids.begin());
  ids.push_back(bookId);
  SyncFiles::Writer writer(PATH);
  const bool written = writer.open() && writer.pod(VERSION) &&
                       std::all_of(ids.begin(), ids.end(), [&writer](const int64_t id) { return writer.pod(id); });
  if (!written || !writer.commit()) LOG_ERR("BookOrbit", "Cannot remember skipping book %lld", (long long)bookId);
}

}  // namespace BookOrbitSkippedBooks
