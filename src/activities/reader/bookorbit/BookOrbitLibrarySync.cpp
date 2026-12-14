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
#include "BookOrbitKeptPosition.h"
#include "BookOrbitSkippedBooks.h"
#include "BookOrbitStatsQueue.h"
#include "BookOrbitSyncClient.h"
#include "BookOrbitSyncMarkerFile.h"
#include "CrossPointSettings.h"
#include "RecentBooksStore.h"
#include "activities/browser/bookorbit/BookOrbitCatalogDownload.h"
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
  openBook = skipPath;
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

void BookOrbitLibrarySync::askRecentlyRead() {
  std::vector<Offer> inProgress;
  inProgress.reserve(MAX_ASKED);
  const bool fetched = BookOrbitCatalogClient::fetchRecentlyRead(
      MAX_ASKED,
      [](const BookOrbitBookInProgress& book, void* opaque) {
        auto& list = *static_cast<std::vector<Offer>*>(opaque);
        if (list.size() == MAX_ASKED || book.lastReadAt == 0) return;
        Offer offer;
        offer.bookId = book.id;
        offer.readAt = book.lastReadAt;
        offer.percent = book.percent;
        offer.title = book.title;
        offer.author = book.author;
        list.push_back(std::move(offer));
      },
      &inProgress);
  if (!fetched) {
    LOG_ERR("BookOrbit", "Library sync: the catalog did not say which books are in progress");
    return;
  }

  // The index calls back with its own file open: the paths are only collected there.
  std::array<int64_t, MAX_ASKED> ids{};
  for (size_t i = 0; i < inProgress.size(); i++) ids[i] = inProgress[i].bookId;
  struct OnCard {
    std::string path;
    size_t index;
  };
  std::vector<OnCard> onCard;
  onCard.reserve(inProgress.size());
  BookOrbitDownloadIndex::lookupAll(
      ids.data(), inProgress.size(),
      [](const size_t i, const std::string& path, void* opaque) {
        static_cast<std::vector<OnCard>*>(opaque)->push_back({path, i});
      },
      &onCard);
  for (OnCard& entry : onCard) {
    consider(std::move(entry.path), inProgress[entry.index].readAt);
    inProgress[entry.index].bookId = 0;  // not one to offer
  }

  const std::vector<int64_t> skippedIds = BookOrbitSkippedBooks::all();
  size_t checked = 0;
  for (Offer& candidate : inProgress) {
    if (candidate.bookId == 0 ||
        std::find(skippedIds.begin(), skippedIds.end(), candidate.bookId) != skippedIds.end()) {
      continue;
    }
    // Each check is two requests: the rest wait for the next sync.
    if (checked++ == MAX_OFFERS_PER_SYNC || wakeRequested()) break;
    checkOffer(std::move(candidate));
  }
}

void BookOrbitLibrarySync::consider(std::string path, const uint32_t readAt) {
  if (path == openBook || waitsForUpdate(path) ||
      std::any_of(books.begin(), books.end(), [&path](const Book& book) { return book.path == path; })) {
    return;
  }
  const std::string hash = BookContentId::contentHash(path);
  if (hash.size() != sizeof(Book::hash) - 1) return;
  const std::string stateDir = BookContentId::stateDirNameForHash(hash);
  Book book;
  EpubReaderUtils::Progress saved;
  if (EpubReaderUtils::loadProgress(path, Epub::cachePathForFilePath(path, CACHE_DIR), saved, "BookOrbit")) {
    // Opened here, as a Recent Book would have been: the same rule as askCatalog().
    const BookOrbitSmartSync::Marker marker = BookOrbitSyncMarkerFile::read(stateDir);
    if (marker.timestamp <= 0 || readAt <= marker.timestamp) return;
    book.syncedAt = marker.timestamp;
    book.changedThere = true;
    LOG_INF("BookOrbit", "Library sync: %s was read elsewhere since its last sync", path.c_str());
  } else {
    if (BookOrbitKeptPosition::keptAt(stateDir) >= readAt) return;
    book.keep = true;
    LOG_INF("BookOrbit", "Library sync: %s was read elsewhere, never here", path.c_str());
  }
  memcpy(book.hash, hash.c_str(), sizeof(book.hash));
  book.path = std::move(path);
  books.push_back(std::move(book));
}

void BookOrbitLibrarySync::checkOffer(Offer candidate) {
  BookOrbitBookDetail detail;
  BookOrbitCatalogFile file;
  if (!BookOrbitCatalogClient::fetchBookDetail(candidate.bookId, detail) ||
      !BookOrbitCatalogDownload::findEpubFile(detail, file)) {
    LOG_ERR("BookOrbit", "Library sync: no EPUB to offer for book %lld", static_cast<long long>(candidate.bookId));
    return;
  }
  // On the card after all, outside the download index: a copy at the path the server's naming
  // template gives it, or a download from before the index.
  std::string path = BookOrbitCatalogDownload::destination(detail, file);
  std::string found;
  if (BookOrbitCatalogDownload::isAlreadyAt(path, file) ||
      BookOrbitCatalogDownload::findOnDevice(candidate.bookId, detail.title, detail.author, found)) {
    if (!found.empty()) path = std::move(found);
    LOG_INF("BookOrbit", "Library sync: book %lld is already at %s", static_cast<long long>(candidate.bookId),
            path.c_str());
    BookOrbitDownloadIndex::record(candidate.bookId, path);
    consider(std::move(path), candidate.readAt);
    return;
  }
  // Last read here: the user removed it from the card, and it stays removed.
  if (!file.fileHash.empty()) {
    KOReaderProgress progress;
    if (BookOrbitSyncClient::getProgress(file.fileHash, progress) == BookOrbitSyncClient::OK &&
        progress.deviceId == BookOrbitSyncClient::deviceId()) {
      LOG_INF("BookOrbit", "Library sync: book %lld was last read here, then removed",
              static_cast<long long>(candidate.bookId));
      BookOrbitSkippedBooks::add(candidate.bookId);
      return;
    }
  }
  candidate.fileId = file.id;
  candidate.variant = std::move(file.downloadVariant);
  candidate.path = std::move(path);
  LOG_INF("BookOrbit", "Library sync: book %lld (%s) is read elsewhere, not on the card",
          static_cast<long long>(candidate.bookId), candidate.title.c_str());
  offered.push_back(std::move(candidate));
}

bool BookOrbitLibrarySync::ask() {
  offered.clear();
  if (!BOOKORBIT_STORE.hasCredentials()) return true;
  askCatalog();
  if (wakeRequested()) return false;
  askRecentlyRead();
  return !wakeRequested();
}

BookOrbitLibrarySync::DownloadResult BookOrbitLibrarySync::download(const size_t index,
                                                                    BookOrbitCatalogDownload::Reporter& reporter) {
  if (index >= offered.size()) return DownloadResult::Failed;
  const Offer& offer = offered[index];
  if (!BookOrbitCatalogDownload::makeFolders(offer.path)) return DownloadResult::Failed;
  LOG_INF("BookOrbit", "Library sync: downloading book %lld to %s (free=%u maxAlloc=%u)",
          static_cast<long long>(offer.bookId), offer.path.c_str(), ESP.getFreeHeap(), ESP.getMaxAllocHeap());
  const HttpDownloader::DownloadError result =
      BookOrbitCatalogDownload::transfer(offer.bookId, offer.fileId, offer.variant, offer.path, reporter);
  if (result == HttpDownloader::ABORTED) return DownloadResult::Cancelled;
  if (result != HttpDownloader::OK) {
    LOG_ERR("BookOrbit", "Library sync: download of book %lld failed (err=%d)", static_cast<long long>(offer.bookId),
            static_cast<int>(result));
    return DownloadResult::Failed;
  }
  totals.downloaded++;
  // Never opened here: its position is kept for its first opening.
  consider(offer.path, offer.readAt);
  return DownloadResult::Done;
}

void BookOrbitLibrarySync::skip(const size_t index) const {
  if (index >= offered.size()) return;
  LOG_INF("BookOrbit", "Library sync: book %lld skipped", static_cast<long long>(offered[index].bookId));
  BookOrbitSkippedBooks::add(offered[index].bookId);
}

void BookOrbitLibrarySync::askPendingHighlights() {
  std::array<const char*, MAX_ASKED> hashes{};
  std::array<size_t, MAX_ASKED> at{};
  size_t count = 0;
  for (size_t i = 0; i < books.size() && count < MAX_ASKED; i++) {
    // A book never opened here gets them with its first sync from the book.
    if (books[i].changedHere || books[i].changedThere || books[i].keep || books[i].hash[0] == '\0') continue;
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

BookOrbitSyncEngine::Outcome BookOrbitLibrarySync::keepPosition(const Book& book) {
  using Outcome = BookOrbitSyncEngine::Outcome;
  KOReaderProgress remote;
  const BookOrbitSyncClient::Error result = BookOrbitSyncClient::getProgress(book.hash, remote);
  if (result == BookOrbitSyncClient::NOT_FOUND) return Outcome::AlreadySynced;  // nothing to keep
  if (result != BookOrbitSyncClient::OK) {
    LOG_ERR("BookOrbit", "Library sync: no position for %s (result=%d, http=%d)", book.path.c_str(),
            static_cast<int>(result), BookOrbitSyncClient::lastHttpCode);
    return Outcome::Failed;
  }
  if (!BookOrbitKeptPosition::keep(BookContentId::bookStateDir(book.path), remote)) return Outcome::Failed;
  LOG_INF("BookOrbit", "Library sync: %s opens at %.0f%% (%s)", book.path.c_str(), remote.percentage * 100,
          remote.device.c_str());
  return Outcome::Applied;
}

void BookOrbitLibrarySync::report(const size_t done, const size_t total) const {
  if (progress.onBook != nullptr) progress.onBook(progress.context, done, total);
}

bool BookOrbitLibrarySync::run() {
  using Outcome = BookOrbitSyncEngine::Outcome;
  offered.clear();
  offered.shrink_to_fit();
  if (books.empty()) return true;
  // One TLS session from here: the pending highlights, then every book's requests.
  auto session = makeUniqueNoThrow<BookOrbitSyncClient::Session>();
  askPendingHighlights();
  if (wakeRequested()) return false;

  books.erase(std::remove_if(books.begin(), books.end(),
                             [](const Book& book) { return !book.changedHere && !book.changedThere && !book.keep; }),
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
    Outcome outcome;
    if (books[i].keep) {
      report(i, total);
      outcome = keepPosition(books[i]);
    } else {
      if (!Epub::hasCache(path, CACHE_DIR)) {
        LOG_INF("BookOrbit", "Library sync: %s has no cache, synced once opened", path.c_str());
        continue;
      }
      report(i, total);
      BookOrbitSyncEngine::Host& host = *this;  // a private base, out of reach of the factory
      auto engine = makeUniqueNoThrow<BookOrbitSyncEngine>(renderer, host, path, /*unattended=*/true);
      if (!engine) {
        LOG_ERR("BookOrbit", "OOM: library sync engine (free=%u maxAlloc=%u)", ESP.getFreeHeap(),
                ESP.getMaxAllocHeap());
        break;
      }
      outcome = engine->sync();
    }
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
