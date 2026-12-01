#include "BookRatings.h"

#include "AppCapabilities.h"

#if CROSSINK_APP_BOOK_RATINGS

#include <Arduino.h>
#include <BookOrbitSyncClient.h>
#include <FsHelpers.h>
#include <HalStorage.h>
#include <KOReaderDocumentId.h>
#include <LibraryBuilder.h>
#include <LibraryFormat.h>
#include <LibraryIndexFile.h>
#include <Logging.h>
#include <Memory.h>
#include <WiFi.h>

#include <algorithm>

#include "BookOrbitCredentialStore.h"
#include "BookOrbitDeviceScan.h"
#include "BookOrbitDownloadIndex.h"
#include "CrossPointSettings.h"
#include "RecentBooksStore.h"
#include "network/BookOrbitCatalogClient.h"

namespace BookRatings {
namespace {

constexpr char RATINGS_DIR[] = "/.crosspoint";
constexpr char TEMP_PATH[] = "/.crosspoint/book_ratings.tmp";
// MAX_ENTRIES full lines, plus room to spot an oversized file.
constexpr size_t MAX_FILE_BYTES = MAX_ENTRIES * MAX_LINE_LENGTH;

// The content hash of every EPUB in the Library, by path hash and size, so the sleep sync can
// ask BookOrbit for their ratings without hashing every book again. Rebuilt by prepareSync().
constexpr char HASHES_PATH[] = "/.crosspoint/book_hashes.bin";
constexpr char HASHES_TEMP_PATH[] = "/.crosspoint/book_hashes.tmp";
constexpr uint32_t HASHES_MAGIC = 0x31485242;  // "BRH1"
// Books hashed per sync: about 12 small reads each, so a large card is covered over a few
// syncs instead of holding one up for minutes.
constexpr size_t HASHES_PER_SYNC = 400;
// The Library index's own ceiling.
constexpr size_t MAX_HASHED_BOOKS = UINT16_MAX;
// Hashes per book-states request: ~4 KB up, ~40 KB of results down.
constexpr size_t PULL_BATCH = 100;

struct HashRecord {
  uint64_t pathHash;
  uint32_t size;
  char hash[HASH_LENGTH];  // all '0' for a Library file that is not an EPUB: never hashed
};
static_assert(sizeof(HashRecord) == 48, "book_hashes.bin records are 48 bytes");

struct HashFileHeader {
  uint32_t magic;
  uint32_t count;
};

bool isEmptyHash(const HashRecord& record) {
  for (const char c : record.hash) {
    if (c != '0') return false;
  }
  return true;
}

// Every record of book_hashes.bin (count set; nullptr and 0 when there is none). Up to
// 65,535 records of 48 bytes: PSRAM, only for the length of a sync step.
std::unique_ptr<HashRecord[]> loadHashes(size_t& count) {
  count = 0;
  if (!Storage.exists(HASHES_PATH)) return nullptr;
  HalFile file;
  if (!Storage.openFileForRead("RATE", HASHES_PATH, file)) return nullptr;
  HashFileHeader header{};
  if (file.read(reinterpret_cast<uint8_t*>(&header), sizeof(header)) != static_cast<int>(sizeof(header)) ||
      header.magic != HASHES_MAGIC || header.count > MAX_HASHED_BOOKS ||
      file.fileSize() != sizeof(header) + static_cast<size_t>(header.count) * sizeof(HashRecord)) {
    file.close();
    LOG_ERR("RATE", "%s is damaged; the books are hashed again", HASHES_PATH);
    return nullptr;
  }
  auto records = makeUniqueNoThrow<HashRecord[]>(header.count > 0 ? header.count : 1);
  if (!records) {
    file.close();
    LOG_ERR("RATE", "OOM: %u book hashes", static_cast<unsigned>(header.count));
    return nullptr;
  }
  const size_t bytes = static_cast<size_t>(header.count) * sizeof(HashRecord);
  const bool read = file.read(reinterpret_cast<uint8_t*>(records.get()), bytes) == static_cast<int>(bytes);
  file.close();
  if (!read) {
    LOG_ERR("RATE", "Could not read %s", HASHES_PATH);
    return nullptr;
  }
  count = header.count;
  return records;
}

bool saveHashes(const HashRecord* records, const size_t count) {
  if (!Storage.ensureDirectoryExists(RATINGS_DIR)) {
    LOG_ERR("RATE", "No %s directory", RATINGS_DIR);
    return false;
  }
  HalFile file;
  if (!Storage.openFileForWrite("RATE", HASHES_TEMP_PATH, file)) return false;
  const HashFileHeader header{HASHES_MAGIC, static_cast<uint32_t>(count)};
  const size_t bytes = count * sizeof(HashRecord);
  bool written = file.write(reinterpret_cast<const uint8_t*>(&header), sizeof(header)) == sizeof(header);
  if (written && bytes > 0) written = file.write(reinterpret_cast<const uint8_t*>(records), bytes) == bytes;
  const bool closed = file.close();
  if (!written || !closed) {
    LOG_ERR("RATE", "Could not write %s", HASHES_TEMP_PATH);
    Storage.remove(HASHES_TEMP_PATH);
    return false;
  }
  if (Storage.exists(HASHES_PATH) && !Storage.remove(HASHES_PATH)) {
    LOG_ERR("RATE", "Could not replace %s", HASHES_PATH);
    return false;
  }
  if (!Storage.rename(HASHES_TEMP_PATH, HASHES_PATH)) {
    LOG_ERR("RATE", "Could not rename %s to %s", HASHES_TEMP_PATH, HASHES_PATH);
    return false;
  }
  return true;
}

// The table lives on the heap: ~28 KB is too much for the reader's and the sync's stacks, and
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
  const auto takeLine = [&](const char* begin, const char* end) {
    if (parseLine(begin, end, table->entries[table->count])) ++table->count;
  };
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
      takeLine(chunk + start, chunk + i);
      start = i + 1;
    }
    kept = available - start;
    if (read == 0) {
      // The last line may lack its newline.
      if (kept > 0 && table->count < MAX_ENTRIES) takeLine(chunk + start, chunk + available);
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
    // BookOrbit keeps half stars and refuses anything finer.
    const uint8_t sent = sendableQuarters(entry.quarters);
    const auto error = BookOrbitSyncClient::setRating(entry.bookId, sent);
    if (error == BookOrbitSyncClient::OK) {
      entry.pending = false;
      entry.quarters = sent;
      changed = true;
      char stars[STARS_TEXT_LENGTH + 1];
      LOG_INF("RATE", "Rating sent: book %lld, %s stars", static_cast<long long>(entry.bookId),
              formatStars(sent, stars, sizeof(stars)));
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
  char stars[STARS_TEXT_LENGTH + 1];
  LOG_INF("RATE", "Rating from BookOrbit: book %lld, %s stars", static_cast<long long>(bookId),
          formatStars(detail.ratingQuarters, stars, sizeof(stars)));
  return takeServerQuarters(table, hash.c_str(), bookId, detail.ratingQuarters, pathHashOf(path));
}

struct PullBatch {
  Table* table;
  const HashRecord* records[PULL_BATCH];
  char hashes[PULL_BATCH][HASH_LENGTH + 1];
  const char* pointers[PULL_BATCH];
  size_t count;
  const char* openHash;  // the open book's, or nullptr
  bool openAnswered;
  bool changed;
  size_t rated;
};

void takePulled(const char* hash, const uint8_t stars, void* context) {
  auto* batch = static_cast<PullBatch*>(context);
  for (size_t i = 0; i < batch->count; ++i) {
    if (strncasecmp(batch->hashes[i], hash, HASH_LENGTH + 1) != 0) continue;
    if (stars > 0) ++batch->rated;
    const int before = find(*batch->table, batch->hashes[i]);
    const uint8_t oldQuarters = before >= 0 ? batch->table->entries[before].quarters : 0;
    if (takeServerQuarters(*batch->table, batch->hashes[i], 0, static_cast<uint8_t>(stars * QUARTERS_PER_STAR),
                           batch->records[i]->pathHash)) {
      batch->changed = true;
      const int after = find(*batch->table, batch->hashes[i]);
      const uint8_t newQuarters = after >= 0 ? batch->table->entries[after].quarters : 0;
      if (newQuarters != oldQuarters) {
        char text[STARS_TEXT_LENGTH + 1];
        LOG_INF("RATE", "Rating from BookOrbit: %s, %s stars", batch->hashes[i],
                formatStars(newQuarters, text, sizeof(text)));
      }
    }
    if (batch->openHash != nullptr && strncasecmp(batch->openHash, hash, HASH_LENGTH + 1) == 0) {
      batch->openAnswered = true;
    }
    return;
  }
}

// BookOrbit's ratings of every hashed Library book, in batches. Sets openAnswered when the
// server answered for `openHash`. True when every request succeeded.
bool pullRatings(Table& table, const char* openHash, bool (*stop)(), bool& changed, bool& openAnswered) {
  size_t count = 0;
  const auto records = loadHashes(count);
  if (!records || count == 0) return false;
  auto batch = makeUniqueNoThrow<PullBatch>();
  if (!batch) {
    LOG_ERR("RATE", "OOM: ratings pull batch");
    return false;
  }
  batch->table = &table;
  batch->openHash = openHash;
  size_t asked = 0;
  size_t rated = 0;
  bool ok = true;
  const std::string deviceModel = SETTINGS.getEffectiveDeviceName();
  for (size_t i = 0; i < count && ok;) {
    batch->count = 0;
    for (; i < count && batch->count < PULL_BATCH; ++i) {
      if (isEmptyHash(records[i])) continue;
      const size_t slot = batch->count++;
      memcpy(batch->hashes[slot], records[i].hash, HASH_LENGTH);
      batch->hashes[slot][HASH_LENGTH] = '\0';
      batch->pointers[slot] = batch->hashes[slot];
      batch->records[slot] = &records[i];
    }
    if (batch->count == 0) break;
    if (stop && stop()) {
      ok = false;
      break;
    }
    batch->rated = 0;
    const auto error =
        BookOrbitSyncClient::fetchRatings(deviceModel, batch->pointers, batch->count, takePulled, batch.get());
    if (error != BookOrbitSyncClient::OK) {
      LOG_INF("RATE", "Ratings not read from BookOrbit (err=%d, http=%d)", static_cast<int>(error),
              BookOrbitSyncClient::lastHttpCode);
      ok = false;
      break;
    }
    asked += batch->count;
    rated += batch->rated;
  }
  changed = batch->changed || changed;
  openAnswered = batch->openAnswered;
  LOG_INF("RATE", "Ratings from BookOrbit: %u of %u books on the card are rated", static_cast<unsigned>(rated),
          static_cast<unsigned>(asked));
  return ok;
}

}  // namespace

uint64_t pathHashOf(const std::string& path) { return library::clixPathHash(path.data(), path.size()); }

namespace {

// Recently opened books already hashed this boot, so a list screen hashes each one once.
// Sized to the recent-books list; DRAM, since the whole set is 144 bytes.
uint64_t hashedRecents[RecentBooksStore::MAX_RECENT_BOOKS];
size_t hashedRecentCount = 0;

bool recentHashedThisBoot(const uint64_t pathHash) {
  for (size_t i = 0; i < hashedRecentCount; ++i) {
    if (hashedRecents[i] == pathHash) return true;
  }
  return false;
}

bool tableHasPath(const Table& table, const uint64_t pathHash) {
  for (size_t i = 0; i < table.count; ++i) {
    if (table.entries[i].pathHash == pathHash) return true;
  }
  return false;
}

// A rated entry with no path hash (rated on the end screen before lists showed stars, or
// pulled before its book was hashed) cannot be placed in a list. Find its book by content
// hash: in the sleep sync's hash file first, then among the recently opened books (each about
// 12 small reads, at most once per boot). Returns how many it placed.
size_t placeUnplacedRatings(Table& table) {
  size_t missing = 0;
  for (size_t i = 0; i < table.count; ++i) missing += table.entries[i].quarters > 0 && table.entries[i].pathHash == 0;
  if (missing == 0) return 0;
  size_t placed = 0;
  size_t count = 0;
  const auto records = loadHashes(count);
  for (size_t i = 0; records && i < count && placed < missing; ++i) {
    if (isEmptyHash(records[i])) continue;
    char hash[HASH_LENGTH + 1];
    memcpy(hash, records[i].hash, HASH_LENGTH);
    hash[HASH_LENGTH] = '\0';
    const int found = find(table, hash);
    if (found < 0 || table.entries[found].pathHash != 0) continue;
    table.entries[found].pathHash = records[i].pathHash;
    ++placed;
  }
  const auto& recents = RECENT_BOOKS.getBooks();
  for (size_t r = 0; r < recents.size() && placed < missing; ++r) {
    const std::string& path = recents[r].path;
    if (!FsHelpers::hasEpubExtension(path)) continue;
    const uint64_t pathHash = pathHashOf(path);
    if (tableHasPath(table, pathHash) || recentHashedThisBoot(pathHash)) continue;
    if (hashedRecentCount < RecentBooksStore::MAX_RECENT_BOOKS) hashedRecents[hashedRecentCount++] = pathHash;
    const std::string hash = KOReaderDocumentId::calculate(path);
    if (!isHash(hash.c_str(), hash.size())) continue;
    const int found = find(table, hash.c_str());
    if (found < 0 || table.entries[found].pathHash != 0) continue;
    table.entries[found].pathHash = pathHash;
    ++placed;
  }
  return placed;
}

}  // namespace

void ListStars::reload() {
  table = load();
  shown = 0;
  if (!table) return;
  const size_t placed = placeUnplacedRatings(*table);
  if (placed > 0) {
    LOG_INF("RATE", "List stars: found %u rated books by their content", static_cast<unsigned>(placed));
    save(*table);
  }
  for (size_t i = 0; i < table->count; ++i) shown += table->entries[i].quarters > 0 && table->entries[i].pathHash != 0;
  LOG_INF("RATE", "List stars: %u rated books", static_cast<unsigned>(shown));
}

void relocate(const std::string& oldPath, const std::string& newPath) {
  const uint64_t from = pathHashOf(oldPath);
  const uint64_t to = pathHashOf(newPath);
  if (from == to) return;
  if (Storage.exists(PATH)) {
    auto table = load();
    bool moved = false;
    for (size_t i = 0; table && i < table->count; ++i) {
      if (table->entries[i].pathHash != from) continue;
      table->entries[i].pathHash = to;
      moved = true;
    }
    if (moved && save(*table)) LOG_INF("RATE", "Rating follows %s -> %s", oldPath.c_str(), newPath.c_str());
  }
  size_t count = 0;
  auto records = loadHashes(count);
  bool moved = false;
  for (size_t i = 0; records && i < count; ++i) {
    if (records[i].pathHash != from) continue;
    records[i].pathHash = to;
    moved = true;
  }
  if (moved) saveHashes(records.get(), count);
}

void prepareSync(bool (*stop)()) {
  if (!BOOKORBIT_STORE.hasCredentials()) return;
  const unsigned long startMs = millis();
  // The BookOrbit theme's device scan has just rebuilt the index; otherwise only a stale one is.
  BookOrbitDeviceScan::refreshLibraryIndex(stop);
  library::LibraryIndexFile index;
  if (!index.open(library::libraryIndexPath())) {
    // No index on the card yet (the Library never opened): build it once, offline.
    library::invalidateLibraryIndex();
    BookOrbitDeviceScan::refreshLibraryIndex(stop);
    if (!index.open(library::libraryIndexPath())) {
      LOG_INF("RATE", "Book hashes: no Library index");
      return;
    }
  }
  const uint16_t books = index.bookCount();
  size_t oldCount = 0;
  auto old = loadHashes(oldCount);
  // Sorted by path hash, so each Library book finds its old record in a binary search.
  if (old) {
    std::sort(old.get(), old.get() + oldCount,
              [](const HashRecord& a, const HashRecord& b) { return a.pathHash < b.pathHash; });
  }
  auto used = makeUniqueNoThrow<bool[]>(oldCount > 0 ? oldCount : 1);
  auto fresh = makeUniqueNoThrow<HashRecord[]>(static_cast<size_t>(books) + oldCount + 1);
  auto checkpoints = makeUniqueNoThrow<uint32_t[]>(library::LibraryIndexFile::FOLDER_CHECKPOINT_COUNT);
  if (!used || !fresh) {
    LOG_ERR("RATE", "OOM: book hashes for %u books", static_cast<unsigned>(books));
    return;
  }
  for (size_t i = 0; i < oldCount; ++i) used[i] = false;
  uint16_t stride = 0;
  if (checkpoints) index.buildFolderCheckpoints(checkpoints.get(), stride);

  size_t freshCount = 0;
  size_t hashed = 0;
  size_t waiting = 0;
  bool stopped = false;
  library::ClixRecord record{};
  std::string path;
  for (uint16_t ordinal = 0; ordinal < books; ++ordinal) {
    if (stop && stop()) {
      stopped = true;
      break;
    }
    uint64_t pathHash = 0;
    if (!index.readRecord(ordinal, record) || !index.readPathHash(record, pathHash)) continue;
    const HashRecord key{pathHash, 0, {}};
    const HashRecord* begin = old.get();
    const HashRecord* end = old.get() + oldCount;
    const HashRecord* match =
        old ? std::lower_bound(begin, end, key,
                               [](const HashRecord& a, const HashRecord& b) { return a.pathHash < b.pathHash; })
            : end;
    if (old && match != end && match->pathHash == pathHash && match->size == record.fileSize) {
      used[match - begin] = true;
      fresh[freshCount++] = *match;
      continue;
    }
    if (hashed >= HASHES_PER_SYNC) {
      ++waiting;
      continue;
    }
    const bool pathRead =
        checkpoints ? index.readPath(record, path, checkpoints.get(), stride) : index.readPath(record, path);
    if (!pathRead) continue;
    HashRecord& out = fresh[freshCount];
    out.pathHash = pathHash;
    out.size = record.fileSize;
    memset(out.hash, '0', sizeof(out.hash));
    if (FsHelpers::hasEpubExtension(path)) {
      const std::string hash = KOReaderDocumentId::calculate(path);
      if (!isHash(hash.c_str(), hash.size())) continue;  // unreadable now: tried again next sync
      memcpy(out.hash, hash.data(), HASH_LENGTH);
      ++hashed;
    }
    ++freshCount;
  }
  // Cut short by a wake: the books not reached keep their old hashes.
  if (stopped) {
    for (size_t i = 0; i < oldCount; ++i) {
      if (!used[i]) fresh[freshCount++] = old[i];
    }
  }
  const bool changed = freshCount != oldCount || hashed > 0;
  if (changed && !saveHashes(fresh.get(), freshCount)) return;
  LOG_INF("RATE", "Book hashes: %u books, %u newly hashed, %u for the next sync (%lu ms)",
          static_cast<unsigned>(freshCount), static_cast<unsigned>(hashed), static_cast<unsigned>(waiting),
          millis() - startMs);

  // A rated book that moved (Move Finished Books to /Read/, a USB copy): its stars follow it.
  auto table = load();
  if (!table) return;
  bool moved = false;
  for (size_t i = 0; i < freshCount; ++i) {
    if (isEmptyHash(fresh[i])) continue;
    char hash[HASH_LENGTH + 1];
    memcpy(hash, fresh[i].hash, HASH_LENGTH);
    hash[HASH_LENGTH] = '\0';
    const int found = find(*table, hash);
    if (found >= 0 && table->entries[found].pathHash != fresh[i].pathHash) {
      table->entries[found].pathHash = fresh[i].pathHash;
      moved = true;
    }
  }
  if (moved) save(*table);
}

uint8_t savedQuarters(const std::string& hash) {
  const auto table = load();
  if (!table) return 0;
  const int found = find(*table, hash.c_str());
  return found >= 0 ? table->entries[found].quarters : 0;
}

bool saveQuarters(const std::string& hash, const std::string& path, const uint8_t quarters) {
  auto table = load();
  if (!table) return false;
  int64_t bookId = 0;
  if (!BookOrbitDownloadIndex::bookIdForPath(path, bookId)) bookId = 0;
  if (!rate(*table, hash.c_str(), quarters, bookId, pathHashOf(path)) || !save(*table)) {
    LOG_ERR("RATE", "Could not save the rating for %s", path.c_str());
    return false;
  }
  char stars[STARS_TEXT_LENGTH + 1];
  LOG_INF("RATE", "Rating saved: %s stars for %s (book %lld)", formatStars(quarters, stars, sizeof(stars)),
          hash.c_str(), static_cast<long long>(table->entries[table->count - 1].bookId));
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
  const std::string openHash = openBookPath.empty() ? std::string() : KOReaderDocumentId::calculate(openBookPath);
  bool changed = false;
  bool openAnswered = false;
  {
    // The ratings share one connection; it closes before the catalog's own request below,
    // so two TLS sessions never hold the heap at once.
    BookOrbitSyncClient::Session session;
    changed = sendPending(*table, stop);
    // Both ways: what was rated in BookOrbit (or cleared there) comes down for every book
    // on the card. A rating still waiting to be sent stays: it is newer.
    if (!(stop && stop())) {
      pullRatings(*table, isHash(openHash.c_str(), openHash.size()) ? openHash.c_str() : nullptr, stop, changed,
                  openAnswered);
    }
  }
  // The open book not hashed yet (it came in since): asked about by its BookOrbit id.
  if (!openAnswered && !(stop && stop())) changed = pullRating(*table, openBookPath) || changed;
  if (changed) save(*table);
}

}  // namespace BookRatings

#endif
