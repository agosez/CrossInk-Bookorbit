#include "BookOrbitLibrarySync.h"

#include <Arduino.h>
#include <Epub.h>
#include <FsHelpers.h>
#include <HalStorage.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <utility>

#include "BookOrbitChangeJournal.h"
#include "BookOrbitCredentialStore.h"
#include "BookOrbitDownloadIndex.h"
#include "BookOrbitStatsQueue.h"
#include "BookOrbitSyncClient.h"
#include "BookOrbitSyncMarkerFile.h"
#include "CrossPointSettings.h"
#include "RecentBooksStore.h"
#include "activities/reader/EpubReaderUtils.h"
#include "network/BookOrbitCatalogClient.h"
#include "util/BookContentId.h"
#include "util/BookUpdateMigration.h"

namespace {
constexpr char CACHE_DIR[] = "/.crosspoint";
// The server or the network is failing every book: the rest wait for the next sync.
constexpr size_t MAX_FAILURES_IN_A_ROW = 2;
constexpr size_t MAX_ASKED = RecentBooksStore::MAX_RECENT_BOOKS;

// The saved position left the place the last sync recorded: read here since.
bool movedSinceSync(const std::string& path, const BookOrbitSmartSync::Marker& marker) {
  if (!marker.hasPosition()) return false;
  EpubReaderUtils::Progress saved;
  if (!EpubReaderUtils::loadProgress(path, Epub::cachePathForFilePath(path, CACHE_DIR), saved, "BookOrbit")) {
    return false;
  }
  return !BookOrbitSmartSync::samePlace({saved.spineIndex, saved.pageNumber, saved.pageCount}, marker.position());
}

// A catalog update the reader has not finished yet: the book is synced once opened.
bool waitsForUpdate(const std::string& path) {
  if (!BookUpdateMigration::pending(path)) return false;
  LOG_INF("BookOrbit", "Library sync: %s waits for its update to finish", path.c_str());
  return true;
}

// The sync loads the book from its cache, which Clear Reading Cache may have taken: built
// again here, before Wi-Fi takes its share of the heap.
void buildCache(const std::string& path) {
  if (Epub::hasCache(path, CACHE_DIR)) return;
  auto epub = makeUniqueNoThrow<Epub>(path, CACHE_DIR);
  if (!epub || !epub->load(true, SETTINGS.embeddedStyle == 0)) {
    LOG_ERR("BookOrbit", "Library sync: cannot load %s", path.c_str());
  }
}
}  // namespace

BookOrbitLibrarySync::BookOrbitLibrarySync(GfxRenderer& renderer, bool (*wake)(), const Progress progress)
    : renderer(renderer), wake(wake), progress(progress) {}

void BookOrbitLibrarySync::prepare(const std::string& skipPath) {
  books.clear();
  totals = Summary{};
  if (!BOOKORBIT_STORE.hasCredentials()) return;

  const std::vector<std::string> journal = BookOrbitChangeJournal::books();
  const auto inJournal = [&journal](const std::string& path) {
    return std::find(journal.begin(), journal.end(), path) != journal.end();
  };
  const auto& recent = RECENT_BOOKS.getBooks();
  books.reserve(recent.size() + std::min(journal.size(), MAX_BOOKS_PER_SYNC));

  // Most recently read first, so the cap keeps the books that matter most.
  for (const RecentBook& entry : recent) {
    if (entry.path == skipPath || !FsHelpers::hasEpubExtension(entry.path) || RecentBooksStore::isMissing(entry) ||
        waitsForUpdate(entry.path)) {
      continue;
    }
    const std::string hash = BookContentId::contentHash(entry.path);
    if (hash.size() != sizeof(Book::hash) - 1) continue;
    Book book;
    book.path = entry.path;
    memcpy(book.hash, hash.c_str(), sizeof(book.hash));
    const std::string stateDir = BookContentId::stateDirNameForHash(hash);
    const BookOrbitSmartSync::Marker marker = BookOrbitSyncMarkerFile::read(stateDir);
    book.syncedAt = marker.timestamp;
    book.changedHere =
        inJournal(entry.path) || movedSinceSync(entry.path, marker) || BookOrbitStatsQueue::queuedCount(stateDir) > 0;
    books.push_back(std::move(book));
  }

  // The journal's other books, the latest change first.
  size_t fromJournal = 0;
  for (auto it = journal.rbegin(); it != journal.rend() && fromJournal < MAX_BOOKS_PER_SYNC; ++it) {
    const std::string& path = *it;
    if (path == skipPath ||
        std::any_of(books.begin(), books.end(), [&path](const Book& book) { return book.path == path; })) {
      continue;
    }
    if (!Storage.exists(path.c_str())) {
      // Moved or deleted outside the app: nothing is left to sync under this path.
      LOG_INF("BookOrbit", "Library sync: %s is gone", path.c_str());
      BookOrbitChangeJournal::forget(path);
      continue;
    }
    if (waitsForUpdate(path)) continue;
    Book book;
    book.path = path;
    book.changedHere = true;
    books.push_back(std::move(book));
    fromJournal++;
  }

  // Only the catalog's downloads have an id the catalog can be asked about. The Recent Books
  // come first in the list.
  std::vector<std::string> paths;
  paths.reserve(MAX_ASKED);
  for (const Book& book : books) {
    if (paths.size() == MAX_ASKED || book.hash[0] == '\0') break;
    paths.push_back(book.path);
  }
  std::array<int64_t, MAX_ASKED> ids{};
  BookOrbitDownloadIndex::bookIdsForPaths(paths.data(), paths.size(), ids.data());
  for (size_t i = 0; i < paths.size(); i++) books[i].bookId = ids[i];

  size_t changedHere = 0;
  for (const Book& book : books) {
    buildCache(book.path);
    if (book.changedHere) changedHere++;
  }
  LOG_INF("BookOrbit", "Library sync: %u books changed here, %u more to ask the server about",
          static_cast<unsigned>(changedHere), static_cast<unsigned>(books.size() - changedHere));
}

void BookOrbitLibrarySync::askCatalog() {
  std::array<int64_t, MAX_ASKED> ids{};
  std::array<size_t, MAX_ASKED> at{};
  size_t count = 0;
  for (size_t i = 0; i < books.size() && count < MAX_ASKED; i++) {
    // Without a sync marker the date says nothing smart sync could act on: such a book waits
    // for a sync of its own, unless highlights wait for it (askPendingHighlights()).
    if (books[i].changedHere || books[i].bookId == 0 || books[i].syncedAt <= 0) continue;
    ids[count] = books[i].bookId;
    at[count] = i;
    count++;
  }
  if (count == 0) return;
  struct Context {
    BookOrbitLibrarySync* self;
    const size_t* at;
  } context{this, at.data()};
  const bool fetched = BookOrbitCatalogClient::fetchReadStatuses(
      ids.data(), count,
      [](const size_t index, const char*, const uint32_t lastReadAt, void* opaque) {
        const auto& ctx = *static_cast<Context*>(opaque);
        Book& book = ctx.self->books[ctx.at[index]];
        if (lastReadAt <= book.syncedAt) return;
        book.changedThere = true;
        LOG_INF("BookOrbit", "Library sync: %s was read elsewhere since its last sync", book.path.c_str());
      },
      &context);
  if (!fetched) LOG_ERR("BookOrbit", "Library sync: the catalog did not say which books were read elsewhere");
}

void BookOrbitLibrarySync::askPendingHighlights() {
  std::array<const char*, MAX_ASKED> hashes{};
  std::array<size_t, MAX_ASKED> at{};
  size_t count = 0;
  for (size_t i = 0; i < books.size() && count < MAX_ASKED; i++) {
    if (books[i].changedHere || books[i].changedThere || books[i].hash[0] == '\0') continue;
    hashes[count] = books[i].hash;
    at[count] = i;
    count++;
  }
  if (count == 0) return;
  struct Context {
    BookOrbitLibrarySync* self;
    const size_t* at;
  } context{this, at.data()};
  const BookOrbitSyncClient::Error result = BookOrbitSyncClient::pendingAnnotationBooks(
      SETTINGS.getEffectiveDeviceName(), hashes.data(), count,
      [](const size_t index, void* opaque) {
        const auto& ctx = *static_cast<Context*>(opaque);
        Book& book = ctx.self->books[ctx.at[index]];
        book.changedThere = true;
        LOG_INF("BookOrbit", "Library sync: highlights wait for %s", book.path.c_str());
      },
      &context);
  if (result == BookOrbitSyncClient::SERVER_ERROR && BookOrbitSyncClient::lastHttpCode == 404) {
    LOG_INF("BookOrbit", "Library sync: this server cannot say which books have highlights waiting");
  } else if (result != BookOrbitSyncClient::OK) {
    LOG_ERR("BookOrbit", "Library sync: pending highlights unknown (result=%d, http=%d)", static_cast<int>(result),
            BookOrbitSyncClient::lastHttpCode);
  }
}

void BookOrbitLibrarySync::report(const size_t done, const size_t total) const {
  if (progress.onBook != nullptr) progress.onBook(progress.context, done, total);
}

bool BookOrbitLibrarySync::run() {
  using Outcome = BookOrbitSyncEngine::Outcome;
  totals = Summary{};
  if (books.empty()) return true;

  askCatalog();
  if (wakeRequested()) return false;
  // One TLS session from here: the pending highlights, then every book's requests.
  auto session = makeUniqueNoThrow<BookOrbitSyncClient::Session>();
  askPendingHighlights();
  if (wakeRequested()) return false;

  books.erase(std::remove_if(books.begin(), books.end(),
                             [](const Book& book) { return !book.changedHere && !book.changedThere; }),
              books.end());
  if (books.size() > MAX_BOOKS_PER_SYNC) {
    LOG_INF("BookOrbit", "Library sync: %u books wait for the next sync",
            static_cast<unsigned>(books.size() - MAX_BOOKS_PER_SYNC));
    books.resize(MAX_BOOKS_PER_SYNC);
  }
  const size_t total = books.size();
  LOG_INF("BookOrbit", "Library sync: %u books to sync", static_cast<unsigned>(total));

  size_t failedInARow = 0;
  for (size_t i = 0; i < total; i++) {
    if (wakeRequested()) return false;
    const std::string& path = books[i].path;
    if (!Epub::hasCache(path, CACHE_DIR)) {
      LOG_INF("BookOrbit", "Library sync: %s has no cache, synced once opened", path.c_str());
      continue;
    }
    report(i, total);
    BookOrbitSyncEngine::Host& host = *this;  // a private base, out of reach of the factory
    auto engine = makeUniqueNoThrow<BookOrbitSyncEngine>(renderer, host, path, /*unattended=*/true);
    if (!engine) {
      LOG_ERR("BookOrbit", "OOM: library sync engine (free=%u maxAlloc=%u)", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
      break;
    }
    const Outcome outcome = engine->sync();
    engine.reset();
    LOG_INF("BookOrbit", "Library sync: %s (outcome=%d)", path.c_str(), static_cast<int>(outcome));
    switch (outcome) {
      case Outcome::Woken:
        return false;
      case Outcome::Failed:
        totals.failed++;
        failedInARow++;
        break;
      case Outcome::Postponed:
      case Outcome::NeedsChoice:
      case Outcome::NoRemoteProgress:
        totals.postponed++;
        failedInARow = 0;
        break;
      case Outcome::AlreadySynced:
      case Outcome::Applied:
      case Outcome::Uploaded:
      case Outcome::NotInLibrary:
        totals.synced++;
        failedInARow = 0;
        break;
    }
    if (failedInARow >= MAX_FAILURES_IN_A_ROW) {
      LOG_ERR("BookOrbit", "Library sync: %u books failed in a row, the rest wait for the next sync",
              static_cast<unsigned>(failedInARow));
      break;
    }
  }
  report(total, total);
  books.clear();
  books.shrink_to_fit();
  LOG_INF("BookOrbit", "Library sync over: %u synced, %u waiting for a choice, %u failed",
          static_cast<unsigned>(totals.synced), static_cast<unsigned>(totals.postponed),
          static_cast<unsigned>(totals.failed));
  return !wakeRequested();
}
