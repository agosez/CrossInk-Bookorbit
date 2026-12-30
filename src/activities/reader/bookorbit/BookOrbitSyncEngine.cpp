#include "BookOrbitSyncEngine.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <HalClock.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>
#include <WallClock.h>

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <ctime>
#include <utility>

#include "BookOrbitAckedMarks.h"
#include "BookOrbitChangeJournal.h"
#include "BookOrbitCollections.h"
#include "BookOrbitCredentialStore.h"
#include "BookOrbitDownloadIndex.h"
#include "BookOrbitRemotePosition.h"
#include "BookOrbitStatsQueue.h"
#include "BookOrbitStatsUpload.h"
#include "BookOrbitSyncLaunch.h"
#include "BookOrbitSyncMarkerFile.h"
#include "CrossPointSettings.h"
#include "KOReaderDocumentId.h"
#include "activities/home/RecentBookProgress.h"
#include "activities/reader/EpubReaderUtils.h"
#include "util/BookContentId.h"

namespace {
// The SNTP client lives behind halClock, whose esp-netif implementation routes every lwIP
// interaction through the core-lock-safe execution path -- this file and KOReaderSyncActivity
// used to carry hand-rolled copies of that discipline.
void syncTimeWithNTP() {
#ifndef SIMULATOR
  // A clock chip is set too: the restart that ends a sync reads the time back from it.
  const bool hasRtc = halClock.isAvailable();
  if (!(hasRtc ? halClock.syncFromNTP() : halClock.syncSystemTimeFromNTP())) {
    LOG_DBG("BookOrbit", "NTP sync unavailable, using fallback");
    return;
  }
  if (hasRtc && (!SETTINGS.clockHasBeenSynced || !SETTINGS.clockDateHasBeenSynced)) {
    SETTINGS.clockHasBeenSynced = 1;
    SETTINGS.clockDateHasBeenSynced = 1;
    SETTINGS.saveToFile();
  }
#endif
}
}  // namespace

BookOrbitSyncEngine::BookOrbitSyncEngine(GfxRenderer& renderer, Host& host, std::string epubPath, LocalPosition local,
                                         const bool unattended)
    : renderer(renderer),
      host(host),
      epubPath(std::move(epubPath)),
      localPosition(std::move(local)),
      localKnown(true),
      unattended(unattended) {}

BookOrbitSyncEngine::BookOrbitSyncEngine(GfxRenderer& renderer, Host& host, std::string epubPath, const bool unattended)
    : renderer(renderer),
      host(host),
      epubPath(std::move(epubPath)),
      localPosition{0, 0, 1, {}},
      localKnown(false),
      unattended(unattended) {}

BookOrbitSyncEngine::Outcome BookOrbitSyncEngine::settled(const Outcome outcome) {
  // No later sync can place a book the server's library lacks, so it stops being one to retry.
  if (outcome == Outcome::NotInLibrary || exchangesDone) BookOrbitChangeJournal::forget(epubPath);
  return outcome;
}

BookOrbitSyncEngine::Outcome BookOrbitSyncEngine::failed(std::string message) {
  failureMessage = std::move(message);
  return Outcome::Failed;
}

bool BookOrbitSyncEngine::decidesAlone() const {
  return unattended || BOOKORBIT_STORE.getSyncBehavior() == BookOrbitSyncBehavior::SMART;
}

void BookOrbitSyncEngine::ensureEpubLoaded() {
  if (!epub) {
    LOG_DBG("BookOrbit", "Loading epub for progress mapping (heap: %u)", (unsigned)ESP.getFreeHeap());
    epub = std::make_shared<Epub>(epubPath, "/.crosspoint");
    epub->setupCacheDir();
    if (!epub->load(false, true)) {
      LOG_ERR("BookOrbit", "Failed to load epub for progress mapping");
      epub.reset();
      return;
    }
    LOG_DBG("BookOrbit", "Epub loaded (heap: %u)", (unsigned)ESP.getFreeHeap());
  }
}

bool BookOrbitSyncEngine::ensureLocalPosition() {
  if (localKnown) return true;
  ensureEpubLoaded();
  if (!epub) return false;
  BookOrbitSyncBook book;
  BookOrbitSyncLaunch::readSavedPosition(epub, 0, book);
  localPosition = {book.spineIndex, book.pageNumber, book.totalPagesInSpine, std::move(book.localProgress)};
  localKnown = true;
  return true;
}

void BookOrbitSyncEngine::setClock() {
  // Each sync has a boot of its own, whose first book sets the clock for the rest.
  static bool set = false;
  if (set) return;
  set = true;
  // Capture the pre-NTP clock so WallClock can compute this power era's correction
  // delta; queued stats stamped before this moment get fixed to exact time below.
  uint32_t epochBeforeNtp = 0;
  WallClock::now(epochBeforeNtp);
  syncTimeWithNTP();
  WallClock::markNtpSynced(epochBeforeNtp);
}

BookOrbitSyncEngine::Outcome BookOrbitSyncEngine::run() {
  setClock();
  if (woken()) return Outcome::Woken;
  return sync();
}

BookOrbitSyncEngine::Outcome BookOrbitSyncEngine::sync() {
  host.showStatus(tr(STR_CALC_HASH));
  return fetchProgress();
}

BookOrbitSyncEngine::Outcome BookOrbitSyncEngine::fetchProgress() {
  // BookOrbit only supports the binary partial-MD5 document hash (no filename option).
  documentHash = KOReaderDocumentId::calculate(epubPath);
  if (documentHash.empty()) return failed(tr(STR_HASH_FAILED));

  LOG_DBG("BookOrbit", "Document hash: %s", documentHash.c_str());

  if (!host.showStatusNow(tr(STR_FETCH_PROGRESS))) {
    LOG_ERR("BookOrbit", "Fetch progress screen could not be rendered synchronously; aborting sync");
    host.releaseNetwork();
    return failed(tr(STR_SYNC_FAILED_MSG));
  }

  // One TLS session for the entire sync, paid right after WiFi came up:
  // Everything after rides it under the kept-session floor.
  // The sessions used to be split (fetch+stats, then highlights+bookmarks,
  // then the upload on its own connection), each fresh handshake re-checked
  // against the 55KB floor.
  //
  // The session is a member and deliberately survives the decision screens: a socket held
  // through a user wait can be closed by the server, but a re-handshake on the kept
  // session fails cleanly (NETWORK_ERROR, retry next sync) where a fresh one was refused
  // outright before it could try.
  //
  // A sync of several books holds one session for all of them (BookOrbitLibrarySync): a
  // session of the book's own would replace it and close its connection.
  if (!BookOrbitSyncClient::hasSession()) session = makeUniqueNoThrow<BookOrbitSyncClient::Session>();
  const BookOrbitSyncClient::Error result = BookOrbitSyncClient::getProgress(documentHash, remoteProgress);
  LOG_INF("BookOrbit", "Progress fetch result=%d (http=%d)", static_cast<int>(result),
          BookOrbitSyncClient::lastHttpCode);

  // Progress fetch reaching the server (even with no stored progress) means auth and
  // connectivity are good: the queued reading-session stats and the highlight and
  // bookmark exchanges all follow on the same session.
  if (result == BookOrbitSyncClient::OK || result == BookOrbitSyncClient::NOT_FOUND) {
    if (!exchangeReadingData()) return Outcome::Woken;
  }

  if (result == BookOrbitSyncClient::NOT_FOUND) {
    if (decidesAlone()) {
      LOG_DBG("BookOrbit", "Smart sync: no remote progress, uploading the local position");
      return uploadLocal();
    }
    return Outcome::NoRemoteProgress;
  }

  if (result != BookOrbitSyncClient::OK) {
    session.reset();
    if (woken()) return Outcome::Woken;  // stopped while the request waited
    return failed(BookOrbitSyncClient::errorString(result));
  }

  return resolveRemoteProgress();
}

bool BookOrbitSyncEngine::exchangeReadingData() {
  const size_t statsAccepted = BookOrbitStatsUpload::uploadQueued(epubPath, documentHash, host);
  if (woken()) return false;

  host.showStatus(tr(STR_SYNCING_HIGHLIGHTS));

  const bool serverAcceptsSidecar = BookOrbitSyncClient::acceptsSidecarState();
  highlights.prepare(serverAcceptsSidecar);
  bookmarks.prepare(serverAcceptsSidecar);
  // The server's changes come down first, then this device's go up. Applied before the
  // returns in fetchProgress(), not after: they leave early for a book the server holds no
  // progress for, and the highlights it just sent would leave with them.
  const bool highlightsExchanged = highlights.exchangeKeys();
  if (highlightsExchanged) {
    if (highlights.hasIncoming()) {
      ensureEpubLoaded();
      if (epub) {
        highlights.drainIncoming(*epub, host);
        // Released for the uploads, which never ran beside it; ensureEpubLoaded() brings it
        // back for the bookmarks and the progress.
        epub.reset();
      } else {
        LOG_ERR("BookOrbit", "Cannot place server highlights without the epub; they stay pending");
        highlights.discardIncoming();
      }
    }
    // What the server sent is acknowledged only once applied, so stopping before that leaves
    // it to be offered again.
    if (woken()) return false;
    highlights.sendBacklog(host);
  }
  if (woken()) return false;
  host.showStatus(tr(STR_SYNCING_BOOKMARKS));
  bookmarks.exchange();
  if (woken()) return false;
  bookmarks.sendBacklog(host);
  if (woken()) return false;
  if (bookmarks.hasIncoming()) {
    ensureEpubLoaded();
    if (epub) {
      bookmarks.drainIncoming(epub, renderer, host);
    } else {
      LOG_ERR("BookOrbit", "Cannot place server bookmarks without the epub; they stay pending");
    }
  }

  // A server that does not take this copy takes none of it until it is the library's: nothing
  // more is left to try from here.
  const bool copyRefused = highlights.documentUnmatched() || documentIncompatible();
  exchangesDone = BookOrbitStatsQueue::queuedCount(BookContentId::bookStateDir(epubPath)) == 0 &&
                  (copyRefused || (highlightsExchanged && bookmarks.finished()));

  // Only the collection sync's deletions ask for it.
  if (BookOrbitCollections::configured()) {
    BookOrbitAckedMarks::record(documentHash, highlightsExchanged && highlights.localChangesSent(),
                                bookmarks.localChangesSent());
  }
  showExchangeSummaries();
  if (woken()) return false;
  // While the session is open: the offer at the end of the sync needs the book to download.
  if (!unattended && documentIncompatible()) resolveUpdateBook();

  recordSweep(statsAccepted);
  return !woken();
}

void BookOrbitSyncEngine::showExchangeSummaries() {
  // Silent when nothing happened, so an ordinary sync does not grow an extra pause.
  if (highlights.changedAnything()) {
    char received[64];
    char sent[64];
    snprintf(received, sizeof(received), tr(STR_HIGHLIGHTS_RECEIVED_FORMAT), static_cast<int>(highlights.added()),
             static_cast<int>(highlights.removed()));
    snprintf(sent, sizeof(sent), tr(STR_HIGHLIGHTS_SENT_FORMAT), static_cast<int>(highlights.sent()),
             static_cast<int>(highlights.deletedOnServer()));
    LOG_INF("BookOrbit", "Highlights received +%u -%u, sent +%u -%lu", (unsigned)highlights.added(),
            (unsigned)highlights.removed(), (unsigned)highlights.sent(),
            static_cast<unsigned long>(highlights.deletedOnServer()));
    host.showSummary(tr(STR_HIGHLIGHTS_SYNCED), received, sent);
  }
  if (bookmarks.changedAnything()) {
    char summary[96];
    snprintf(summary, sizeof(summary), tr(STR_BOOKMARKS_SYNCED_FORMAT), static_cast<int>(bookmarks.sent()),
             static_cast<int>(bookmarks.added()), static_cast<int>(bookmarks.removed()));
    host.showSummary(summary, nullptr, nullptr);
  }
}

void BookOrbitSyncEngine::recordSweep(const size_t statsAccepted) {
  // Recorded before any progress push: the push is what triggers the server's session
  // estimation, and a sweep already on file is what suppresses it (and retires the
  // duplicate estimates earlier syncs may have left). A failure never fails the sync —
  // the next sync records another one, and the server's sweep window spans many syncs.
  const auto sweepResult =
      BookOrbitSyncClient::completeSweep(SETTINGS.getEffectiveDeviceName(), highlights.documentUnmatched() ? 0 : 1,
                                         static_cast<uint32_t>(statsAccepted), highlights.sent());
  if (sweepResult != BookOrbitSyncClient::OK) {
    const int httpCode = BookOrbitSyncClient::lastHttpCode;
    if (httpCode == 404 || httpCode == 405 || httpCode == 501) {
      // This BookOrbit server predates the sweeps endpoint; it does not estimate
      // sessions from sync pushes either, so there is nothing to suppress.
      LOG_INF("BookOrbit", "Server has no sweeps endpoint (http=%d); skipping sweep record", httpCode);
    } else {
      LOG_ERR("BookOrbit", "Sweep record failed (result=%d, http=%d); server may estimate duplicate sessions",
              static_cast<int>(sweepResult), httpCode);
    }
  }
}

void BookOrbitSyncEngine::resolveUpdateBook() {
  int64_t bookId = 0;
  if (!BookOrbitDownloadIndex::bookIdForPath(epubPath, bookId)) bookId = 0;
  if (bookId == 0) {
    // Not a catalog download (copied to the card, or the index lost it): the server still
    // resolves this copy's older hash to its book. A bare hash stays out of Books to Review.
    const BookOrbitSyncClient::MatchQuery query{documentHash.c_str(), nullptr, nullptr};
    char libraryVersion[BookOrbitSyncClient::LIBRARY_VERSION_SIZE] = {};
    BookOrbitSyncClient::matchCheck(
        SETTINGS.getEffectiveDeviceName(), &query, 1,
        [](const char*, const int64_t matchedBookId, int64_t, bool, void* context) {
          *static_cast<int64_t*>(context) = matchedBookId;
        },
        &bookId, libraryVersion);
  }
  bookToUpdate = bookId;
  LOG_INF("BookOrbit", "This copy differs from the library file (book %lld)", static_cast<long long>(bookToUpdate));
}

BookOrbitSyncEngine::Outcome BookOrbitSyncEngine::resolveRemoteProgress() {
  ensureEpubLoaded();
  if (!epub || !ensureLocalPosition()) {
    session.reset();
    return failed("");
  }

  remotePos = BookOrbitRemotePosition::toLocal(epub, renderer, remoteProgress, localPosition.spineIndex,
                                               localPosition.totalPagesInSpine);
  remoteLocalPercent = BookOrbitRemotePosition::localPercent(*epub, remotePos);
  const BookOrbitSmartSync::Position local{localPosition.spineIndex, localPosition.pageNumber,
                                           localPosition.totalPagesInSpine};
  const BookOrbitSmartSync::Position remote{remotePos.spineIndex, remotePos.pageNumber, remotePos.totalPages};

  if (decidesAlone()) {
    if (const std::optional<Outcome> outcome = decideAutomatically(local, remote)) return *outcome;
  }

  if (unattended) {
    // Nobody is there to answer the choice screen; the next manual sync asks it.
    LOG_INF("BookOrbit", "Sleep sync: progress left for the next manual sync");
    session.reset();
    return Outcome::Postponed;
  }
  return Outcome::NeedsChoice;
}

std::optional<BookOrbitSyncEngine::Outcome> BookOrbitSyncEngine::decideAutomatically(
    const BookOrbitSmartSync::Position& local, const BookOrbitSmartSync::Position& remote) {
  const std::string stateDir = BookContentId::bookStateDir(epubPath);
  const BookOrbitSmartSync::Marker lastSync = BookOrbitSyncMarkerFile::read(stateDir);
  LOG_DBG("BookOrbit",
          "Smart decision: local spine=%d page=%d, remote spine=%d page=%d/%d, serverTs=%lld; last sync ts=%lld "
          "spine=%u page=%u/%u",
          local.spineIndex, local.pageNumber, remote.spineIndex, remote.pageNumber, remote.pageCount,
          (long long)remoteProgress.timestamp, (long long)lastSync.timestamp, (unsigned)lastSync.spineIndex,
          (unsigned)lastSync.pageNumber, (unsigned)lastSync.pageCount);
  switch (BookOrbitSmartSync::decide(local, remote, remoteProgress.timestamp, lastSync)) {
    case BookOrbitSmartSync::Decision::AlreadySynced:
      // Both sides agree; refresh the marker so the next visit still knows
      // whether the server moved in the meantime.
      BookOrbitSyncMarkerFile::write(stateDir, remoteProgress.timestamp, BookOrbitSmartSync::furtherOf(local, remote));
      session.reset();  // no request follows; free the TLS session before the reader reloads
      return settled(Outcome::AlreadySynced);
    case BookOrbitSmartSync::Decision::ApplyRemote:
      return applyRemote();
    case BookOrbitSmartSync::Decision::UploadLocal:
      return uploadLocal();
    case BookOrbitSmartSync::Decision::AskNoHistory:
      LOG_DBG("BookOrbit", "Smart sync: no sync history for this book yet, showing the choice screen");
      return std::nullopt;
    case BookOrbitSmartSync::Decision::AskConflict:
      LOG_DBG("BookOrbit", "Smart sync: progress and sync history disagree, showing the choice screen");
      return std::nullopt;
  }
  return std::nullopt;
}

BookOrbitSyncEngine::Outcome BookOrbitSyncEngine::applyRemote() {
  session.reset();  // applying remote progress is local work; free the TLS session first
  assert(epub);
  const CrossPointPosition& position = remotePos;
  const int pageCount = std::max(position.totalPages, position.pageNumber + 1);
  if (pageCount != position.totalPages) {
    LOG_DBG("BookOrbit", "Adjusted remote page count before save: page=%d count=%d -> %d", position.pageNumber,
            position.totalPages, pageCount);
  }
  // Persist the content coordinate too, as KOReaderSyncActivity does. The page number alone
  // is a fraction of an *estimated* chapter total; the reader can only rescale it once the
  // chapter is fully laid out, and with incremental indexing it opens the chapter before
  // that, so the raw page was shown as-is and landed behind whenever the estimate ran short.
  // The offset resolves as soon as the build reaches it, whatever the final page count.
  // (The mapper streams raw XHTML and cannot skip CSS-hidden subtrees the way layout does;
  // that skews the offset and the page fraction alike, so it is no reason to prefer one.)
  const std::optional<uint32_t> visibleTextOffset =
      position.hasVisibleTextOffset ? std::optional<uint32_t>(position.visibleTextOffset) : std::nullopt;
  if (!EpubReaderUtils::saveProgress(*epub, position.spineIndex, position.pageNumber, pageCount, visibleTextOffset)) {
    return failed(tr(STR_SAVE_PROGRESS_FAILED));
  }
  RecentBookProgress::saveCachedEpubPercent(*epub, position.spineIndex, position.pageNumber, pageCount);
  // Manual applies record the marker too, so the history smart sync reads is
  // already there the day the option gets switched on.
  BookOrbitSyncMarkerFile::write(BookContentId::bookStateDir(epubPath), remoteProgress.timestamp,
                                 {position.spineIndex, position.pageNumber, pageCount});
  return settled(Outcome::Applied);
}

BookOrbitSyncEngine::Outcome BookOrbitSyncEngine::uploadLocal() {
  // Since CrossInk v2.0.0 an unresolvable position comes back invalid instead of as a
  // guessed /body/p[N] path, which could send other readers to the start of the book.
  if (!ensureLocalPosition() || !localPosition.progress.valid || localPosition.progress.xpath.empty()) {
    LOG_ERR("BookOrbit", "Local position has no structural xpointer; not uploading it");
    session.reset();
    host.releaseNetwork();
    return failed(tr(STR_SYNC_FAILED_MSG));
  }
  if (!host.showUploadNow()) {
    LOG_ERR("BookOrbit", "Upload progress screen could not be rendered synchronously; aborting upload");
    session.reset();
    host.releaseNetwork();
    return failed(tr(STR_SYNC_FAILED_MSG));
  }

  if (epub) {
    epub.reset();
    LOG_DBG("BookOrbit", "Released epub before upload (heap: %u)", (unsigned)ESP.getFreeHeap());
  }

  KOReaderProgress progress;
  progress.document = documentHash;
  progress.progress = localPosition.progress.xpath;
  progress.percentage = localPosition.progress.percentage;
  progress.device = SETTINGS.getEffectiveDeviceName();
  progress.timestamp = time(nullptr);  // NTP was synced in run(); BookOrbit uses this to break ties

  if (woken()) return Outcome::Woken;
  const auto result = BookOrbitSyncClient::updateProgress(progress);

  session.reset();
  host.releaseNetwork();

  // The progress fetch has just reached this server's sync routes, so a 404 here is not a
  // missing endpoint: BookOrbit answers "Book not found for the given document hash".
  if (result == BookOrbitSyncClient::SERVER_ERROR && BookOrbitSyncClient::lastHttpCode == 404) {
    LOG_INF("BookOrbit", "Progress not uploaded: the server's library has no file with this hash");
    failureMessage = tr(STR_BOOKORBIT_SYNC_NOT_IN_LIBRARY);
    return settled(Outcome::NotInLibrary);
  }
  if (result != BookOrbitSyncClient::OK) {
    LOG_ERR("BookOrbit", "Progress upload failed (result=%d, http=%d)", static_cast<int>(result),
            BookOrbitSyncClient::lastHttpCode);
    if (woken()) return Outcome::Woken;
    return failed(BookOrbitSyncClient::errorString(result));
  }

  BookOrbitSyncMarkerFile::write(BookContentId::bookStateDir(epubPath), progress.timestamp,
                                 {localPosition.spineIndex, localPosition.pageNumber, localPosition.totalPagesInSpine});
  return settled(Outcome::Uploaded);
}

std::optional<std::string> BookOrbitSyncEngine::remoteChapterTitle() const {
  const int tocIndex = epub->getTocIndexForSpineIndex(remotePos.spineIndex);
  if (tocIndex < 0) return std::nullopt;
  return epub->getTocItem(tocIndex).title;
}

bool BookOrbitSyncEngine::localIsAhead() const {
  return BookOrbitSmartSync::isAhead(
      {localPosition.spineIndex, localPosition.pageNumber, localPosition.totalPagesInSpine},
      {remotePos.spineIndex, remotePos.pageNumber, remotePos.totalPages});
}
