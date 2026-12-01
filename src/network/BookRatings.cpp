#include "BookRatings.h"

#include "AppCapabilities.h"

#if CROSSINK_APP_BOOK_RATINGS

#include <Arduino.h>
#include <BookOrbitSyncClient.h>
#include <HalStorage.h>
#include <KOReaderDocumentId.h>
#include <Logging.h>
#include <Memory.h>
#include <WiFi.h>

#include "BookOrbitCredentialStore.h"
#include "BookOrbitDownloadIndex.h"
#include "CrossPointSettings.h"
#include "network/BookOrbitCatalogClient.h"

namespace BookRatings {
namespace {

constexpr char RATINGS_DIR[] = "/.crosspoint";
constexpr char TEMP_PATH[] = "/.crosspoint/book_ratings.tmp";
// MAX_ENTRIES full lines, plus room to spot an oversized file.
constexpr size_t MAX_FILE_BYTES = MAX_ENTRIES * MAX_LINE_LENGTH;

// The table lives on the heap: ~3 KB is too much for the reader's and the sync's stacks, and
// both read it once per screen or sync, so it is never held for long.
std::unique_ptr<Table> load() {
  auto table = makeUniqueNoThrow<Table>();
  if (!table) {
    LOG_ERR("RATE", "OOM: ratings table (%u bytes)", static_cast<unsigned>(sizeof(Table)));
    return nullptr;
  }
  if (!Storage.exists(PATH)) return table;
  HalFile file;
  if (!Storage.openFileForRead("RATE", PATH, file)) return table;
  const size_t size = file.fileSize();
  if (size > MAX_FILE_BYTES) {
    file.close();
    LOG_ERR("RATE", "%s is too large (%u bytes); ignoring it", PATH, static_cast<unsigned>(size));
    return table;
  }
  // Read through a line-sized buffer: the whole file would be another 4 KB at once.
  char chunk[MAX_LINE_LENGTH * 2];
  size_t kept = 0;
  bool readFailed = false;
  while (table->count < MAX_ENTRIES) {
    const int read = file.read(chunk + kept, sizeof(chunk) - kept);
    if (read < 0) {
      readFailed = true;
      break;
    }
    const size_t available = kept + static_cast<size_t>(read);
    if (available == 0) break;
    size_t start = 0;
    for (size_t i = 0; i < available && table->count < MAX_ENTRIES; ++i) {
      if (chunk[i] != '\n') continue;
      if (parseLine(chunk + start, chunk + i, table->entries[table->count])) ++table->count;
      start = i + 1;
    }
    kept = available - start;
    if (read == 0) {
      // The last line may lack its newline.
      if (kept > 0 && table->count < MAX_ENTRIES &&
          parseLine(chunk + start, chunk + available, table->entries[table->count])) {
        ++table->count;
      }
      break;
    }
    if (kept == sizeof(chunk)) {
      LOG_ERR("RATE", "%s has an overlong line; reading stops there", PATH);
      break;
    }
    memmove(chunk, chunk + start, kept);
  }
  file.close();
  if (readFailed) LOG_ERR("RATE", "Could not read %s to the end", PATH);
  return table;
}

bool save(const Table& table) {
  if (!Storage.ensureDirectoryExists(RATINGS_DIR)) {
    LOG_ERR("RATE", "No %s directory", RATINGS_DIR);
    return false;
  }
  HalFile file;
  if (!Storage.openFileForWrite("RATE", TEMP_PATH, file)) return false;
  bool written = true;
  char line[MAX_LINE_LENGTH];
  for (size_t i = 0; i < table.count && written; ++i) {
    const size_t length = serializeLine(table.entries[i], line, sizeof(line));
    if (length == 0) continue;  // a malformed entry is dropped, not written
    written = file.write(line, length) == length;
  }
  const bool closed = file.close();
  if (!written || !closed) {
    LOG_ERR("RATE", "Could not write %s", TEMP_PATH);
    Storage.remove(TEMP_PATH);
    return false;
  }
  // The old file stays until the new one is complete.
  if (Storage.exists(PATH) && !Storage.remove(PATH)) {
    LOG_ERR("RATE", "Could not replace %s", PATH);
    return false;
  }
  if (!Storage.rename(TEMP_PATH, PATH)) {
    LOG_ERR("RATE", "Could not rename %s to %s", TEMP_PATH, PATH);
    return false;
  }
  return true;
}

struct MatchResult {
  Table* table;
  size_t resolved;
};

// The ids of the pending ratings that have none: the download index knows the books the
// catalog downloaded only by path, so the server resolves the hashes (POST /plugin/match-check).
// A bare hash stays out of BookOrbit's "Books to Review". Returns how many it resolved.
size_t resolveBookIds(Table& table) {
  size_t count = 0;
  for (size_t i = 0; i < table.count; ++i) count += table.entries[i].pending && table.entries[i].bookId == 0 ? 1 : 0;
  if (count == 0) return 0;
  // Up to 64 queries (1.5 KB): too large for the stack, released when the call returns.
  auto queries = makeUniqueNoThrow<BookOrbitSyncClient::MatchQuery[]>(count);
  if (!queries) {
    LOG_ERR("RATE", "OOM: %u match queries", static_cast<unsigned>(count));
    return 0;
  }
  size_t queued = 0;
  for (size_t i = 0; i < table.count; ++i) {
    const Entry& entry = table.entries[i];
    if (entry.pending && entry.bookId == 0) queries[queued++] = {entry.hash, nullptr, nullptr};
  }
  MatchResult result{&table, 0};
  char libraryVersion[BookOrbitSyncClient::LIBRARY_VERSION_SIZE] = {};
  const auto error = BookOrbitSyncClient::matchCheck(
      SETTINGS.getEffectiveDeviceName(), queries.get(), queued,
      [](const char* hash, const int64_t bookId, int64_t, void* context) {
        auto* match = static_cast<MatchResult*>(context);
        const int found = find(*match->table, hash);
        if (found < 0 || match->table->entries[found].bookId != 0) return;
        match->table->entries[found].bookId = bookId;
        ++match->resolved;
      },
      &result, libraryVersion);
  LOG_INF("RATE", "Ratings: BookOrbit knows %u of %u unlinked books (err=%d)", static_cast<unsigned>(result.resolved),
          static_cast<unsigned>(queued), static_cast<int>(error));
  return result.resolved;
}

// Sends every waiting rating. True when the table changed.
bool sendPending(Table& table, bool (*stop)()) {
  size_t waiting = 0;
  for (size_t i = 0; i < table.count; ++i) waiting += table.entries[i].pending ? 1 : 0;
  if (waiting == 0) return false;
  LOG_INF("RATE", "Ratings: sending %u to BookOrbit", static_cast<unsigned>(waiting));
  bool changed = resolveBookIds(table) > 0;
  for (size_t i = 0; i < table.count; ++i) {
    if (stop && stop()) break;
    Entry& entry = table.entries[i];
    if (!entry.pending) continue;
    if (entry.bookId == 0) {
      LOG_INF("RATE", "Rating for %s stays on the card: BookOrbit does not know the book", entry.hash);
      continue;
    }
    const auto error = BookOrbitSyncClient::setRating(entry.bookId, entry.stars);
    if (error == BookOrbitSyncClient::OK) {
      entry.pending = false;
      changed = true;
      LOG_INF("RATE", "Rating sent: book %lld, %u stars", static_cast<long long>(entry.bookId),
              static_cast<unsigned>(entry.stars));
    } else if (error == BookOrbitSyncClient::NOT_FOUND) {
      // The book left the library: its id can never take the rating. Look it up again.
      LOG_INF("RATE", "Rating not sent: BookOrbit has no book %lld", static_cast<long long>(entry.bookId));
      entry.bookId = 0;
      changed = true;
    } else {
      LOG_INF("RATE", "Rating not sent (err=%d, http=%d); it waits for the next sync", static_cast<int>(error),
              BookOrbitSyncClient::lastHttpCode);
      break;  // the server or the network is down: the rest would fail the same way
    }
  }
  return changed;
}

// The open book's rating on BookOrbit, so its end screen starts from it. True when the table
// changed.
bool pullRating(Table& table, const std::string& path) {
  if (path.empty()) return false;
  const std::string hash = KOReaderDocumentId::calculate(path);
  if (!isHash(hash.c_str(), hash.size())) return false;
  const int found = find(table, hash.c_str());
  if (found >= 0 && table.entries[found].pending) return false;  // the newer rating is ours
  int64_t bookId = found >= 0 ? table.entries[found].bookId : 0;
  if (bookId == 0 && !BookOrbitDownloadIndex::bookIdForPath(path, bookId)) bookId = 0;
  if (bookId == 0) {
    const BookOrbitSyncClient::MatchQuery query{hash.c_str(), nullptr, nullptr};
    char libraryVersion[BookOrbitSyncClient::LIBRARY_VERSION_SIZE] = {};
    BookOrbitSyncClient::matchCheck(
        SETTINGS.getEffectiveDeviceName(), &query, 1,
        [](const char*, const int64_t matchedBookId, int64_t, void* context) {
          *static_cast<int64_t*>(context) = matchedBookId;
        },
        &bookId, libraryVersion);
  }
  if (bookId == 0) {
    LOG_INF("RATE", "Rating: BookOrbit does not know the open book");
    return false;
  }
  BookOrbitBookDetail detail;
  if (!BookOrbitCatalogClient::fetchBookDetail(bookId, detail)) {
    LOG_INF("RATE", "Rating: could not read book %lld from BookOrbit", static_cast<long long>(bookId));
    return false;
  }
  LOG_INF("RATE", "Rating from BookOrbit: book %lld, %u stars", static_cast<long long>(bookId),
          static_cast<unsigned>(detail.rating));
  return takeServerRating(table, hash.c_str(), bookId, detail.rating);
}

}  // namespace

uint8_t savedStars(const std::string& hash) {
  const auto table = load();
  if (!table) return 0;
  const int found = find(*table, hash.c_str());
  return found >= 0 ? table->entries[found].stars : 0;
}

bool saveStars(const std::string& hash, const std::string& path, const uint8_t stars) {
  auto table = load();
  if (!table) return false;
  int64_t bookId = 0;
  if (!BookOrbitDownloadIndex::bookIdForPath(path, bookId)) bookId = 0;
  if (!rate(*table, hash.c_str(), stars, bookId) || !save(*table)) {
    LOG_ERR("RATE", "Could not save the rating for %s", path.c_str());
    return false;
  }
  LOG_INF("RATE", "Rating saved: %u stars for %s (book %lld)", static_cast<unsigned>(stars), hash.c_str(),
          static_cast<long long>(table->entries[table->count - 1].bookId));
  // Wi-Fi is off in a book, so this is rare: a connection already up sends it at once.
  if (WiFi.status() == WL_CONNECTED && BOOKORBIT_STORE.hasCredentials()) {
    BookOrbitSyncClient::Session session;
    if (sendPending(*table, nullptr)) save(*table);
  }
  return true;
}

void syncWithBookOrbit(const std::string& openBookPath, bool (*stop)()) {
  if (!BOOKORBIT_STORE.hasCredentials()) return;
  auto table = load();
  if (!table) return;
  bool changed = false;
  {
    // The ratings share one connection; it closes before the catalog's own request below,
    // so two TLS sessions never hold the heap at once.
    BookOrbitSyncClient::Session session;
    changed = sendPending(*table, stop);
  }
  if (!(stop && stop())) changed = pullRating(*table, openBookPath) || changed;
  if (changed) save(*table);
}

}  // namespace BookRatings

#endif
