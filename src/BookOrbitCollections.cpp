#include "BookOrbitCollections.h"

#include <DownloadFileSwap.h>
#include <FilePublication.h>
#include <FsHelpers.h>
#include <HalStorage.h>
#include <KOReaderDocumentId.h>
#include <LibraryBuilder.h>
#include <Logging.h>
#include <MD5Builder.h>
#include <Memory.h>
#include <PersistableStore.h>
#include <Utf8.h>

#include <algorithm>
#include <cstddef>
#include <cstring>

#include "BookOrbitCollectionSnapshot.h"
#include "BookOrbitCredentialStore.h"
#include "BookOrbitDownloadIndex.h"
#include "BookOrbitSkippedBooks.h"
#include "BookOrbitSyncClient.h"
#include "BookmarkStore.h"
#include "ClippingStore.h"
#include "CrossPointSettings.h"
#include "CrossPointState.h"
#include "RecentBooksStore.h"
#include "activities/browser/bookorbit/BookOrbitCatalogDownload.h"
#include "activities/reader/EpubReaderUtils.h"
#include "activities/reader/bookorbit/BookOrbitAckedMarks.h"
#include "activities/reader/bookorbit/BookOrbitSyncMarkerFile.h"
#include "sync/BookSyncFile.h"
#include "sync/SyncPending.h"
#include "util/BookCacheUtils.h"
#include "util/BookContentId.h"
#include "util/BookUpdateMigration.h"

namespace BookOrbitCollections {
namespace {
using Kind = BookOrbitHomeShelfKind;
constexpr char TAG[] = "Collections";
// From this many failures in a row, the server has to answer a plain request for the run to go
// on: a lost connection would fail every book left, a few broken ones must not hide the others.
constexpr unsigned FAILURES_BEFORE_PROBE = 2;
// And from this many the run stops even so.
constexpr unsigned MAX_FAILURES_IN_A_ROW = 8;

std::string directory() {
  MD5Builder hash;
  hash.begin();
  hash.add(BOOKORBIT_STORE.getServerUrl().c_str());
  hash.add("\n");
  hash.add(BOOKORBIT_STORE.getUsername().c_str());
  hash.calculate();
  return std::string("/.crosspoint/collections_") + hash.toString().c_str();
}

const char* section(Kind kind) { return kind == Kind::COLLECTION ? "collections" : "smart-scopes"; }

bool sourceFrom(const char* kind, const char* id, const char* name, BookOrbitHomeShelfSource& out) {
  if (!kind || !id || !name || !*id || !*name || strlen(id) >= sizeof(out.id) ||
      strspn(id, "0123456789") != strlen(id) || *id == '0')
    return false;
  if (strcmp(kind, "collections") == 0)
    out.kind = Kind::COLLECTION;
  else if (strcmp(kind, "smart-scopes") == 0)
    out.kind = Kind::SMART_SCOPE;
  else
    return false;
  strcpy(out.id, id);
  const size_t n = utf8SafeTruncateBuffer(name, std::min(strlen(name), sizeof(out.name) - 1));
  memcpy(out.name, name, n);
  out.name[n] = 0;
  return true;
}

bool accountMatches(const JsonDocument& doc) {
  return doc["version"] == 1 && doc["server"] == BOOKORBIT_STORE.getServerUrl().c_str() &&
         doc["user"] == BOOKORBIT_STORE.getUsername().c_str();
}
void identify(JsonDocument& doc) {
  doc["version"] = 1;
  doc["server"] = BOOKORBIT_STORE.getServerUrl();
  doc["user"] = BOOKORBIT_STORE.getUsername();
}

// Same-boot scratch on the card. Only one descriptor is resident alongside the transfer.
struct Job {
  int64_t book = 0;
  int64_t file = 0;
  uint32_t previous = 0;  // One-based record number in the committed snapshot, or zero.
  char title[96] = {};    // Display title in the same-boot SD plan; only one job is resident.
  char version[40] = {};
  char path[320] = {};
  char variant[20] = {};
  char partialHash[33] = {};
};

const char* filename(const char* path) {
  const char* slash = strrchr(path, '/');
  return slash ? slash + 1 : path;
}

// Reading the server may not have yet: deleting the EPUB would strand it.
bool readingPending(const std::string& path, const std::string& hash) {
  if (strcasecmp(path.c_str(), APP_STATE.openEpubPath.c_str()) == 0) return true;
  // Older firmware stored marks by filename. The reader migrates them on open.
  if (ClippingStore::hasStoredStateForFilePath(path, "epub") || BookmarkStore::hasStoredStateForFilePath(path, "epub"))
    return true;
  if (!BookOrbitAckedMarks::upToDate(hash)) return true;
  const auto state = BookContentId::stateDirNameForHash(hash);
  for (const auto& dir : {state, Epub::cachePathForFilePath(path, "/.crosspoint")}) {
    if (Storage.exists((dir + "/bookorbit_stats.bin").c_str())) return true;
    const auto progressPath = dir + "/progress.bin";
    if (!Storage.exists(progressPath.c_str()) && !Storage.exists((progressPath + ".bak").c_str())) continue;
    const auto marker = BookOrbitSyncMarkerFile::read(state);
    EpubReaderUtils::Progress pos;
    if (!marker.hasPosition() || !EpubReaderUtils::loadProgressPath(progressPath, pos, TAG) ||
        marker.spineIndex != pos.spineIndex || marker.pageNumber != pos.pageNumber || marker.pageCount != pos.pageCount)
      return true;
  }
  return false;
}

bool reserveSources(Sources& sources, size_t count) {
  if (count <= sources.capacity()) return true;
  if (count > INT16_MAX - 2 ||
      count * sizeof(BookOrbitHomeShelfSource) > byteHeapSnapshot(MemoryPool::Internal).largest) {
    LOG_ERR(TAG, "Source list is too large (%u)", static_cast<unsigned>(count));
    return false;
  }
  sources.reserve(count);
  return true;
}

bool collectSources(Sources& available, const Sources* wanted) {
  available.clear();
  if (wanted && !reserveSources(available, wanted->size())) return false;
  for (auto kind : {Kind::COLLECTION, Kind::SMART_SCOPE}) {
    if (wanted && std::none_of(wanted->begin(), wanted->end(), [&](const auto& s) { return s.kind == kind; })) continue;
    for (int page = 1;; ++page) {
      BookOrbitFacetPage entries;
      if (!BookOrbitCatalogClient::fetchSectionEntries(section(kind), page, entries, true)) {
        if (page == 1 && kind == Kind::SMART_SCOPE && HttpDownloader::lastHttpStatus == 404) break;
        return false;
      }
      if (entries.hasNext && entries.entries.empty()) return false;
      if (!wanted && !reserveSources(available, available.size() + entries.entries.size())) return false;
      for (const auto& entry : entries.entries) {
        BookOrbitHomeShelfSource source;
        if (!sourceFrom(section(kind), entry.id.c_str(), entry.title.c_str(), source)) return false;
        if (wanted && std::none_of(wanted->begin(), wanted->end(), [&](const auto& s) { return s.sameAs(source); }))
          continue;
        if (available.size() >= available.capacity()) return false;
        available.push_back(source);
      }
      if (!entries.hasNext) break;
    }
  }
  return true;
}

struct Run {
  explicit Run(Reporter& reporter) : reporter(reporter) {}
  Reporter& reporter;
  Summary summary;
  const std::string dir = directory();
  Snapshot snapshot{dir};
  Member previous;
  struct Match {
    size_t index;
    char hash[33];
    int64_t book, file;
    bool compatible;
  };
  // Once a book needs a match, keep the next jobs in plan order. Only entries
  // with a hash need a server lookup. The batch stays off the network task stack.
  static constexpr size_t BATCH_SIZE = 8;
  Match batch[BATCH_SIZE] = {};
  size_t queued = 0;
  Selection selection;
  bool manifest = false;
  HalFile plan;
  Job job;
  size_t jobs = 0;
  // Where the run stands, for carryOver(): plan entries before `settled` and departed members
  // before `departuresSettled` are done with, the rest keep the record they had.
  size_t settled = 0;
  uint32_t departuresSettled = 0;
  bool sourcesConfirmed = false;
  unsigned failedInARow = 0;
  std::vector<size_t> ends;  // End of each source in the plan. Manifest IDs are sorted within each source.

  bool stop() {
    if (!reporter.cancelRequested()) return false;
    summary.result = Result::Cancelled;
    return true;
  }
  void setTitle(const std::string& title) {
    const size_t n = utf8SafeTruncateBuffer(title.c_str(), std::min(title.size(), sizeof(job.title) - 1));
    memcpy(job.title, title.c_str(), n);
    job.title[n] = 0;
  }
  // The first thing that went wrong is the one named at the end.
  void note(Result result, const char* subject = "") {
    if (summary.result != Result::Complete) return;
    summary.result = result;
    summary.subject = subject;
  }
  bool describe(const BookOrbitBookDetail& detail, const BookOrbitCatalogFile& file) {
    const auto path = BookOrbitCatalogDownload::destination(detail, file);
    if (file.id <= 0 || path.empty() || path.front() != '/' || !FsHelpers::hasEpubExtension(path) ||
        path.find("/../") != std::string::npos || path.size() >= sizeof(job.path) ||
        file.contentVersion.size() >= sizeof(job.version) || file.downloadVariant.size() >= sizeof(job.variant) ||
        file.fileHash.size() >= sizeof(job.partialHash))
      return false;
    setTitle(detail.title);
    job.file = file.id;
    strcpy(job.version, file.contentVersion.c_str());
    strcpy(job.path, path.c_str());
    strcpy(job.variant, file.downloadVariant.c_str());
    strcpy(job.partialHash, file.fileHash.c_str());
    return true;
  }
  static bool stage(const BookOrbitBookDetail& detail, const BookOrbitCatalogFile& file, void* ctx) {
    auto& run = *static_cast<Run*>(ctx);
    if (run.stop()) return false;
    run.job = {};
    run.job.book = detail.id;
    // One the plan cannot hold keeps no file: install() asks for its details, and counts it as
    // failed if they are no better, without stopping the others.
    if (file.id && !run.describe(detail, file)) run.setTitle(detail.title);
    if (run.plan.write(&run.job, sizeof(Job)) != sizeof(Job)) return false;
    ++run.jobs;
    return true;
  }
  bool loadJob(size_t index) {
    return plan.seekSet(index * sizeof(job)) && plan.read(&job, sizeof(job)) == sizeof(job);
  }

  static bool identifyCopies(Match* entries, size_t count) {
    BookOrbitSyncClient::MatchQuery queries[BATCH_SIZE];
    size_t queryCount = 0;
    for (size_t i = 0; i < count; ++i) {
      if (entries[i].hash[0]) queries[queryCount++] = {entries[i].hash, nullptr, nullptr};
    }
    struct Batch {
      Match* entries;
      size_t count;
    } matches{entries, count};
    auto found = [](const char* hash, int64_t book, int64_t file, bool compatible, void* ctx) {
      auto& batch = *static_cast<Batch*>(ctx);
      for (size_t i = 0; i < batch.count; ++i) {
        auto& entry = batch.entries[i];
        if (strcmp(entry.hash, hash) == 0) {
          entry.book = book;
          entry.file = file;
          entry.compatible = compatible;
        }
      }
    };
    char version[BookOrbitSyncClient::LIBRARY_VERSION_SIZE] = {};
    return BookOrbitSyncClient::matchCheck(SETTINGS.getEffectiveDeviceName(), queries, queryCount, found, &matches,
                                           version) == BookOrbitSyncClient::OK;
  }

  enum class Copy { Missing, Current, Update, Unknown, Collision };
  Copy compare(const std::string& hash, const Match* match) const {
    if (hash == job.partialHash) return Copy::Current;
    if (previous.book && previous.localHash == hash) {
      const bool sameFile =
          previous.file == job.file && (previous.variant.empty() || !*job.variant || previous.variant == job.variant);
      if (!sameFile || (!previous.version.empty() && *job.version && previous.version != job.version) ||
          (!previous.remoteHash.empty() && *job.partialHash && previous.remoteHash != job.partialHash))
        return Copy::Update;
      if ((*job.version && previous.version == job.version) ||
          (*job.partialHash && previous.remoteHash == job.partialHash))
        return Copy::Current;
    }
    if (!match) return Copy::Unknown;
    if (match->book != job.book) return Copy::Collision;
    return match->compatible && (match->file == 0 || match->file == job.file) ? Copy::Current : Copy::Update;
  }

  void reportBook(size_t index, Action action) {
    const size_t source = std::upper_bound(ends.begin(), ends.end(), index) - ends.begin();
    const size_t start = source ? ends[source - 1] : 0;
    reporter.collectionProgress(selection.sources[source].name, source + 1, selection.sources.size(), action,
                                job.title[0] ? job.title : filename(job.path),
                                {index - start + 1, ends[source] - start});
  }

  // Stop ends the run: cancelled, full card, or a plan or snapshot that cannot be read or written.
  enum class Outcome { Done, BookFailed, Stop };

  Outcome download(const std::string& path, std::string& hash, size_t index) {
    if (!BookOrbitCatalogDownload::makeFolders(path)) return Outcome::BookFailed;
    reportBook(index, Action::Transferring);
    const BookOrbitCatalogDownload::ExpectedCopy expected{hash.c_str(), job.partialHash};
    const auto error = BookOrbitCatalogDownload::transfer(job.book, job.file, job.variant, path, reporter, &expected);
    if (error == HttpDownloader::ABORTED || error == HttpDownloader::INSUFFICIENT_SPACE) {
      summary.result = error == HttpDownloader::ABORTED ? Result::Cancelled : Result::Full;
      summary.subject.clear();
      return Outcome::Stop;
    }
    if (error != HttpDownloader::OK) return Outcome::BookFailed;
    ++summary.downloaded;
    failedInARow = 0;
    hash = *job.partialHash ? std::string(job.partialHash) : KOReaderDocumentId::calculate(path);
    return hash.empty() ? Outcome::BookFailed : Outcome::Done;
  }

  // Checks one planned book, and downloads it when the card has no current copy. A copy only the
  // server can identify is queued instead, with the books after it (pending is null).
  Outcome install(size_t index, const Match* pending) {
    previous = {};
    if (job.previous && (!snapshot.read(job.previous - 1, previous) || previous.book != job.book)) return Outcome::Stop;
    if (!job.file) {
      BookOrbitBookDetail detail;
      BookOrbitCatalogFile file;
      if (!BookOrbitCatalogClient::fetchBookDetail(job.book, detail, /*requireId=*/true) || detail.id != job.book)
        return Outcome::BookFailed;
      if (!BookOrbitCatalogDownload::findEpubFile(detail, file) || !describe(detail, file)) {
        LOG_ERR(TAG, "Book %lld has no EPUB this reader can place", static_cast<long long>(job.book));
        return Outcome::BookFailed;
      }
      // Keep the legacy detail for a batched hash check.
      if (!plan.seekSet(index * sizeof(job)) || plan.write(&job, sizeof(job)) != sizeof(job)) return Outcome::Stop;
    }

    // While gathering matches the displayed book stays at the front of the queue.
    if (!queued || pending) reportBook(index, Action::Checking);
    const Match* match = pending && pending->hash[0] ? pending : nullptr;
    std::string path, hash;
    bool indexed = BookOrbitDownloadIndex::lookup(job.book, path);
    if (!indexed) {
      if (!previous.path.empty() && !Storage.exists(previous.path.c_str()) && !DownloadFileSwap::recover(previous.path))
        return Outcome::BookFailed;
      path = !previous.path.empty() && Storage.exists(previous.path.c_str()) ? previous.path : job.path;
    }
    bool downloaded = previous.downloaded;
    for (;;) {
      if (!FilePublication::isSafeDestination(path.c_str()) || !FsHelpers::hasEpubExtension(path))
        return Outcome::BookFailed;
      if (!Storage.exists(path.c_str()) && !DownloadFileSwap::recover(path)) return Outcome::BookFailed;
      Copy state = Copy::Missing;
      hash.clear();
      if (Storage.exists(path.c_str())) {
        if (BookUpdateMigration::pending(path)) BookUpdateMigration::begin(path, false);
        hash = KOReaderDocumentId::calculate(path);
        if (hash.empty() || (match && hash != match->hash)) return Outcome::BookFailed;
        state = compare(hash, match);
      }
      if (!pending && (queued || state == Copy::Unknown)) {
        auto& entry = batch[queued++];
        entry = {};
        entry.index = index;
        if (state == Copy::Unknown) strcpy(entry.hash, hash.c_str());
        return Outcome::Done;
      }
      if (state == Copy::Unknown) {
        Match other{};
        strcpy(other.hash, hash.c_str());
        if (!identifyCopies(&other, 1)) return Outcome::BookFailed;
        state = compare(hash, &other);
      }
      if (state == Copy::Current) {
        if (!indexed) BookOrbitDownloadIndex::record(job.book, path);
        break;
      }
      if (state == Copy::Missing || state == Copy::Update) {
        const auto outcome = download(path, hash, index);
        if (outcome != Outcome::Done) return outcome;
        // An update leaves the copy whose it was.
        if (state == Copy::Missing) downloaded = true;
        break;
      }
      // An unrelated file has this path: what the sync had put there is gone.
      downloaded = false;
      if (path == job.path) {
        ++summary.deferred;
        note(Result::Conflict, job.title);
        if (previous.book) return snapshot.append(previous) ? Outcome::Done : Outcome::Stop;
        hash.clear();
        break;
      }
      // An unrelated file now occupies the indexed path. Try the catalog destination.
      path = job.path;
      indexed = false;
      match = nullptr;
    }
    previous.book = job.book;
    previous.file = job.file;
    previous.downloaded = downloaded;
    previous.variant = job.variant;
    previous.version = job.version;
    previous.remoteHash = job.partialHash;
    previous.localHash = hash;
    previous.path = path;
    return snapshot.append(previous) ? Outcome::Done : Outcome::Stop;
  }

  // install(), a book's failure being its own: its record stays as it was and the run goes on,
  // unless the server is gone. False: the run stops.
  bool settle(size_t index, const Match* pending = nullptr) {
    const auto outcome = install(index, pending);
    if (outcome == Outcome::Stop) return false;
    if (outcome == Outcome::Done) return true;
    if (queued && !pending) {
      // Books before it still wait for the server's answer: it takes its turn after them, so that
      // `settled` splits the plan in two.
      auto& entry = batch[queued++];
      entry = {};
      entry.index = index;
      return true;
    }
    LOG_ERR(TAG, "Book %lld failed: %s", static_cast<long long>(job.book), job.path);
    ++summary.failed;
    ++summary.deferred;
    note(Result::BookFailed, job.title);
    if (previous.book && !snapshot.append(previous)) return false;
    if (++failedInARow < FAILURES_BEFORE_PROBE) return true;
    bool supported;
    if (failedInARow < MAX_FAILURES_IN_A_ROW && !stop() && BookOrbitCatalogClient::hasCollectionManifest(supported))
      return true;
    LOG_ERR(TAG, "%u books failed in a row, the rest wait for the next sync", failedInARow);
    settled = index + 1;
    return false;
  }

  bool flushMatches() {
    if (!queued) return true;
    if (!identifyCopies(batch, queued)) return false;
    for (size_t i = 0; i < queued; ++i) {
      if (stop() || !loadJob(batch[i].index) || !settle(batch[i].index, &batch[i])) return false;
      settled = batch[i].index + 1;
    }
    queued = 0;
    return true;
  }

  bool checkSources() {
    if (selection.sources.empty()) return true;
    Sources available;
    if (!collectSources(available, &selection.sources)) return false;
    for (const auto& selected : selection.sources) {
      if (std::none_of(available.begin(), available.end(), [&](const auto& s) { return selected.sameAs(s); })) {
        summary.result = Result::Unavailable;
        summary.subject = selected.name;
        return false;
      }
    }
    return true;
  }

  // A member no chosen collection lists any more. False stops the run, with the member kept.
  bool evict(const Member& member) {
    // The user's own copy stays on the card; it is only no longer followed.
    if (!member.downloaded) return true;
    // Before the first deletion: a collection that is gone also lists nothing.
    if (!sourcesConfirmed && !checkSources()) return false;
    sourcesConfirmed = true;
    // Look up an absence against the server again before touching the EPUB. In
    // particular an offset-paged legacy listing may shift while it is being read.
    // The manifest's cannot, and it has no lookup of one book in a SmartScope: listing the whole
    // scope again for each departed book would cost more than the check is worth.
    const int64_t book = member.book;
    for (const auto& source : selection.sources) {
      if (manifest && source.kind == Kind::SMART_SCOPE) continue;
      bool present = false;
      auto found = [](const BookOrbitBookDetail&, const BookOrbitCatalogFile&, void* ctx) {
        *static_cast<bool*>(ctx) = true;
        return true;
      };
      if (stop() || !BookOrbitCatalogClient::visitCollection(source, manifest, book, found, &present)) return false;
      if (present) return snapshot.append(member);
    }
    std::string path;
    if (!BookOrbitDownloadIndex::lookup(book, path)) path = member.path;
    if (!FilePublication::isSafeDestination(path.c_str()) || !FsHelpers::hasEpubExtension(path)) return true;
    // Another catalog book's download took this file over.
    int64_t indexedBook;
    if (BookOrbitDownloadIndex::bookIdForPath(path, indexedBook) && indexedBook != book) return true;
    if (!Storage.exists(path.c_str()) && !DownloadFileSwap::recover(path)) return keep(member);
    if (!Storage.exists(path.c_str())) return true;
    if (BookUpdateMigration::pending(path)) BookUpdateMigration::begin(path, false);
    const auto hash = KOReaderDocumentId::calculate(path);
    if (hash.empty()) return keep(member);
    if (hash != member.localHash) {
      LOG_INF(TAG, "Not the copy this sync downloaded, it stays: %s", path.c_str());
      return true;
    }
    if (readingPending(path, hash)) {
      note(Result::Protected);
      return keep(member);
    }
    reporter.collectionProgress("", 0, selection.sources.size(), Action::Removing, filename(path.c_str()));
    if (stop()) return false;
    if (!Storage.remove(path.c_str())) {
      LOG_ERR(TAG, "Cannot delete %s", path.c_str());
      return keep(member);
    }
    LOG_INF(TAG, "Deleted %s, out of the chosen collections", path.c_str());
    ++summary.removed;
    forget(book, path);
    return true;
  }
  bool keep(const Member& member) {
    ++summary.deferred;
    return snapshot.append(member);
  }
  // What the card remembers of a deleted book by its path. Its highlights, bookmarks, position and
  // reading stats stay, for the day it comes back.
  static void forget(int64_t book, const std::string& path) {
    std::string stale;
    BookOrbitDownloadIndex::lookup(book, stale);  // drops the entry, its file being gone
    // Else a sync of all books would offer it again while another device reads it.
    BookOrbitSkippedBooks::add(book);
    RECENT_BOOKS.removeByPath(path);
    SyncPending::removePath(path);
    BookSyncFile::onDeleted(path);
    clearBookCache(path);
    library::invalidateLibraryIndex();
  }

  // Only IDs are read during lookup. Older catalogs order by title, so those
  // ranges are searched linearly. The plan stays on the card in both cases.
  bool locate(int64_t id, size_t sourceCount, size_t& found, size_t before = SIZE_MAX) {
    found = jobs;
    size_t start = 0;
    for (size_t source = 0; source < sourceCount; ++source) {
      size_t low = start, high = std::min(ends[source], before);
      while (low < high) {
        const size_t index = manifest ? low + (high - low) / 2 : low;
        int64_t candidate;
        if (!plan.seekSet(index * sizeof(Job)) || plan.read(&candidate, sizeof(candidate)) != sizeof(candidate))
          return false;
        if (candidate == id) {
          found = index;
          return true;
        }
        if (manifest && candidate > id)
          high = index;
        else
          low = index + 1;
      }
      start = ends[source];
    }
    return true;
  }

  // Associate each old member with the first source that still wants it. The
  // record number lives only in the SD plan, so the union never has to fit in RAM.
  bool linkPrevious() {
    for (uint32_t n = 0; n < snapshot.count; ++n) {
      size_t index;
      if (stop() || !snapshot.read(n, previous) || !locate(previous.book, ends.size(), index)) return false;
      const uint32_t record = n + 1;
      if (index != jobs && (!plan.seekSet(index * sizeof(Job) + offsetof(Job, previous)) ||
                            plan.write(&record, sizeof(record)) != sizeof(record)))
        return false;
    }
    return true;
  }

  bool installAll() {
    size_t index = 0;
    for (size_t source = 0; source < ends.size(); ++source) {
      for (; index < ends[source]; ++index) {
        size_t duplicate;
        if (stop() || !loadJob(index) || !locate(job.book, manifest ? source : source + 1, duplicate, index))
          return false;
        if (duplicate == jobs && !settle(index)) return false;
        if (queued == BATCH_SIZE && !flushMatches()) return false;
        if (!queued) settled = index + 1;
      }
    }
    if (!flushMatches()) return false;
    settled = jobs;  // the last entries may be repeats of an earlier collection's
    return true;
  }

  bool prune() {
    for (uint32_t n = 0; n < snapshot.count; ++n) {
      size_t index;
      if (stop() || !snapshot.read(n, previous) || !locate(previous.book, ends.size(), index)) return false;
      if (index == jobs) {
        reporter.collectionProgress("", 0, selection.sources.size(), Action::Checking, filename(previous.path.c_str()));
        if (!evict(previous)) return false;
      }
      departuresSettled = n + 1;
    }
    return true;
  }

  // The members this run did not get to keep their record. Without it a stopped run would lose
  // track of the books it did download: the next one would take them for the user's own.
  bool carryOver() {
    if (settled >= jobs && departuresSettled >= snapshot.count) return true;
    for (uint32_t n = 0; n < snapshot.count; ++n) {
      size_t index;
      if (!snapshot.read(n, previous) || !locate(previous.book, ends.size(), index)) return false;
      const bool done = index == jobs ? n < departuresSettled : index < settled;
      if (!done && !snapshot.append(previous)) return false;
    }
    return true;
  }

  bool execute() {
    const auto state = load(selection);
    if (state != Load::Ready) return state == Load::Missing;
    if (!selection.sources.empty() && (!BookOrbitCatalogClient::hasCollectionManifest(manifest) || !checkSources()))
      return false;
    const auto scratch = dir + "/plan.tmp";
    if (!Storage.openFileForWrite(TAG, scratch, plan)) return false;
    bool ok = true;
    ends.reserve(selection.sources.size());
    for (const auto& source : selection.sources) {
      reporter.collectionProgress(source.name, ends.size() + 1, selection.sources.size(), Action::Checking, "");
      ok = BookOrbitCatalogClient::visitCollection(source, manifest, 0, stage, this);
      if (!ok) {
        summary.subject = source.name;
        if (HttpDownloader::lastHttpStatus == 403 || HttpDownloader::lastHttpStatus == 404)
          summary.result = Result::Unavailable;
        break;
      }
      ends.push_back(jobs);
      ++summary.sourcesChecked;
    }
    ok = plan.close() && ok;
    if (ok) {
      plan = Storage.open(scratch.c_str(), O_RDWR);
      ok = plan && plan.fileSize64() == static_cast<uint64_t>(jobs) * sizeof(Job) && snapshot.open() &&
           linkPrevious() && snapshot.stage();
    }
    if (ok) {
      ok = installAll();
      // Deletions only follow a run that saw every book through.
      if (ok && !summary.failed) {
        if (selection.deleteOnRemoval)
          ok = prune();
        else
          departuresSettled = snapshot.count;
      }
      ok = carryOver() && snapshot.publish() && ok;
    }
    plan.close();
    Storage.remove(scratch.c_str());
    return ok;
  }
};
}  // namespace

bool configured() { return PersistableStoreBase::hasStoreFile((directory() + "/sources.json").c_str()); }

Load load(Selection& selection) {
  selection = {};
  const auto path = directory() + "/sources.json";
  if (!PersistableStoreBase::hasStoreFile(path.c_str())) return Load::Missing;
  JsonDocument doc;
  if (!PersistableStoreBase::readDocFromFile(path.c_str(), doc) || !accountMatches(doc) ||
      !doc["sources"].is<JsonArray>())
    return Load::Failed;
  if (!doc["deleteOnRemoval"].isUnbound() && !doc["deleteOnRemoval"].is<bool>()) return Load::Failed;
  selection.deleteOnRemoval = doc["deleteOnRemoval"] | false;
  selection.automatic = doc["automatic"] | false;
  if (!reserveSources(selection.sources, doc["sources"].size())) return Load::Failed;
  for (JsonObjectConst row : doc["sources"].as<JsonArrayConst>()) {
    BookOrbitHomeShelfSource source;
    if (!sourceFrom(row["kind"], row["id"], row["name"], source)) return Load::Failed;
    selection.sources.push_back(source);
  }
  return Load::Ready;
}

bool syncsAutomatically() {
  if (!configured()) return false;
  Selection selection;
  return load(selection) == Load::Ready && selection.automatic;
}

bool save(const Sources& sources, bool deleteOnRemoval, bool automatic, const uint16_t* selectedRows, size_t count) {
  const auto dir = directory();
  if (!Storage.exists(dir.c_str()) && !Storage.mkdir(dir.c_str())) return false;
  JsonDocument doc;
  identify(doc);
  doc["deleteOnRemoval"] = deleteOnRemoval;
  doc["automatic"] = automatic;
  auto list = doc["sources"].to<JsonArray>();
  for (size_t i = 0; i < count; ++i) {
    const auto& source = sources[selectedRows ? selectedRows[i] : i];
    auto row = list.add<JsonObject>();
    row["kind"] = section(source.kind);
    row["id"] = source.id;
    row["name"] = source.name;
  }
  if (measureJson(doc) > PersistableStoreBase::MAX_STORE_BYTES) {
    LOG_ERR(TAG, "Source selection exceeds the settings file limit");
    return false;
  }
  return PersistableStoreBase::writeDocToFileAtomic((dir + "/sources.json").c_str(), doc);
}

std::unique_ptr<uint16_t[]> options(Sources& available, const Sources& selected) {
  if (!collectSources(available, nullptr)) return nullptr;
  const auto findSource = [&](const auto& source) {
    return std::find_if(available.begin(), available.end(), [&](const auto& s) { return s.sameAs(source); });
  };
  for (const auto& source : selected) {
    if (findSource(source) != available.end()) continue;
    // A deleted source stays in the picker until the user can deselect it.
    if (!reserveSources(available, available.size() + 1)) return nullptr;
    const auto position = source.kind == Kind::COLLECTION
                              ? std::find_if(available.begin(), available.end(),
                                             [](const auto& s) { return s.kind == Kind::SMART_SCOPE; })
                              : available.end();
    available.insert(position, source);
  }
  // Two bytes per option for this visit, plus room for repeated rows in saved settings.
  auto order = makeUniqueNoThrow<uint16_t[]>(available.size() + selected.size());
  if (!order) {
    LOG_ERR(TAG, "Cannot allocate collection picker selection");
    return nullptr;
  }
  for (size_t i = 0; i < selected.size(); ++i) {
    order[i] = static_cast<uint16_t>(findSource(selected[i]) - available.begin());
  }
  return order;
}

Summary run(Reporter& reporter) {
  // Keep the transfer descriptor and source list off the loop task's network stack.
  auto work = makeUniqueNoThrow<Run>(reporter);
  if (!work) {
    LOG_ERR(TAG, "Cannot allocate collection sync workspace");
    Summary failed;
    failed.result = Result::Failed;
    return failed;
  }
  if (!work->execute()) {
    LOG_ERR(TAG, "Collection sync stopped (at %s)", work->summary.subject.c_str());
    if (reporter.cancelRequested()) {
      work->summary.result = Result::Cancelled;
      work->summary.subject.clear();
    } else if (work->summary.result != Result::Unavailable && work->summary.result != Result::Full &&
               work->summary.result != Result::Cancelled) {
      work->summary.result = Result::Failed;
    }
  }
  return std::move(work->summary);
}
}  // namespace BookOrbitCollections
