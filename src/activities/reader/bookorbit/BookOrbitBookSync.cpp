#include "BookOrbitBookSync.h"

#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cassert>
#include <ctime>

#include "BookOrbitRemotePosition.h"
#include "BookOrbitStatsUpload.h"
#include "BookOrbitSyncMarkerFile.h"
#include "CrossPointSettings.h"
#include "activities/home/RecentBookProgress.h"
#include "activities/reader/EpubReaderUtils.h"
#include "util/BookContentId.h"
#include "util/BookUpdateMigration.h"

void BookOrbitBookSync::ensureEpubLoaded() {
  if (!epub) {
    LOG_DBG("BookOrbit", "Loading epub for progress mapping (heap: %u)", (unsigned)ESP.getFreeHeap());
    epub = makeUniqueNoThrow<Epub>(epubPath, "/.crosspoint");
    if (!epub) {
      LOG_ERR("BookOrbit", "Cannot allocate EPUB for %s", epubPath.c_str());
      return;
    }
    epub->setupCacheDir();
    if (!epub->load(false, true)) {
      LOG_ERR("BookOrbit", "Failed to load epub for progress mapping");
      epub.reset();
      return;
    }
    LOG_DBG("BookOrbit", "Epub loaded (heap: %u)", (unsigned)ESP.getFreeHeap());
  }
}

BookOrbitExchangeResult BookOrbitBookSync::exchangeData(GfxRenderer& renderer, BookOrbitSyncReporter& reporter,
                                                        bool drainBookmarks) {
  const auto stats = BookOrbitStatsUpload::uploadQueued(epubPath, documentHash, reporter);
  if (reporter.wakeRequested()) return {BookOrbitMatch::Unknown, false};

  const bool acceptsSidecar = BookOrbitSyncClient::acceptsSidecarState();
  reporter.setStatus(tr(STR_SYNCING_HIGHLIGHTS));
  auto result = exchangeHighlights(reporter, acceptsSidecar);
  if (reporter.wakeRequested()) return {result.match, false};
  reporter.setStatus(tr(STR_SYNCING_BOOKMARKS));
  result.include(exchangeBookmarks(renderer, reporter, acceptsSidecar, drainBookmarks));
  result.complete = result.complete && stats.complete;
  recordSweep(stats.accepted, result.match != BookOrbitMatch::Unmatched);
  return result;
}

BookOrbitExchangeResult BookOrbitBookSync::exchangeHighlights(BookOrbitSyncReporter& reporter, bool acceptsSidecar) {
  const bool prepared = highlights.prepare(acceptsSidecar);
  auto result = highlights.exchangeKeys();
  if (result.match != BookOrbitMatch::Matched) return result;
  result.complete = result.complete && prepared;
  if (highlights.hasIncoming()) {
    ensureEpubLoaded();
    if (epub) {
      result.include(highlights.drainIncoming(*epub, reporter));
      epub.reset();  // leave room for uploads beside TLS
    } else {
      LOG_ERR("BookOrbit", "Cannot place server highlights without the epub; they stay pending");
      result.complete = false;
      highlights.discardIncoming();
    }
  }
  if (reporter.wakeRequested()) return {result.match, false};
  if (result.match == BookOrbitMatch::Matched) result.include(highlights.sendBacklog(reporter));
  return result;
}

BookOrbitExchangeResult BookOrbitBookSync::exchangeBookmarks(GfxRenderer& renderer, BookOrbitSyncReporter& reporter,
                                                             bool acceptsSidecar, bool drainBookmarks) {
  // One book can hold 1024 bookmarks. Bound pulls from a server that keeps offering acknowledged changes.
  constexpr size_t maxRounds = 1024 / BOOKORBIT_BOOKMARK_BATCH + 1;
  BookOrbitExchangeResult result{BookOrbitMatch::Unknown, true};
  for (size_t round = 0; round < maxRounds; ++round) {
    const bool prepared = bookmarks.prepare(acceptsSidecar, round == 0);
    result.include(bookmarks.exchange());
    if (reporter.wakeRequested()) return {result.match, false};
    result.complete = result.complete && prepared;
    if (result.match == BookOrbitMatch::Outdated || result.match == BookOrbitMatch::Unmatched) return result;
    if (bookmarks.hasIncoming()) {
      ensureEpubLoaded();
      if (!epub) {
        LOG_ERR("BookOrbit", "Cannot place server bookmarks without the epub; they stay pending");
        return {result.match, false};
      }
      if (!bookmarks.applyIncoming(epub, renderer)) result.complete = false;
    }
    if (!drainBookmarks || !bookmarks.hasMore() || !result.complete) return result;
  }
  return {result.match, false};
}

void BookOrbitBookSync::recordSweep(const size_t statsAccepted, const bool matched) {
  // Recorded before any progress push: the push is what triggers the server's session
  // estimation, and a sweep already on file is what suppresses it (and retires the
  // duplicate estimates earlier syncs may have left). A failure never fails the sync —
  // the next sync records another one, and the server's sweep window spans many syncs.
  const auto sweepResult = BookOrbitSyncClient::completeSweep(SETTINGS.getEffectiveDeviceName(), matched ? 1 : 0,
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

bool BookOrbitBookSync::saveRemote(const CrossPointPosition& position, const int64_t timestamp) {
  assert(epub);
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
    return false;
  }
  RecentBookProgress::saveCachedEpubPercent(*epub, position.spineIndex, position.pageNumber, pageCount);
  // Manual applies record the marker too, so the history smart sync reads is
  // already there the day the option gets switched on.
  BookOrbitSyncMarkerFile::write(BookContentId::bookStateDir(epubPath), timestamp,
                                 {position.spineIndex, position.pageNumber, pageCount});
  return true;
}

BookOrbitSyncClient::Error BookOrbitBookSync::uploadLocal(const KOReaderPosition& localProgress,
                                                          const BookOrbitSmartSync::Position& position) {
  KOReaderProgress progress;
  progress.document = documentHash;
  progress.progress = localProgress.xpath;
  progress.percentage = localProgress.percentage;
  progress.device = SETTINGS.getEffectiveDeviceName();
  progress.timestamp = time(nullptr);  // BookOrbit uses the synced clock to break ties.

  const auto result = BookOrbitSyncClient::updateProgress(progress);

  if (result == BookOrbitSyncClient::OK) {
    BookOrbitSyncMarkerFile::write(BookContentId::bookStateDir(epubPath), progress.timestamp, position);
  }
  return result;
}

namespace {
BookOrbitBookSync::Result networkResult(const BookOrbitSyncClient::Error result) {
  using Result = BookOrbitBookSync::Result;
  if (result == BookOrbitSyncClient::OK) return Result::Synced;
  if (result == BookOrbitSyncClient::AUTH_FAILED || BookOrbitSyncClient::lastHttpCode == 403) return Result::AuthFailed;
  if (result == BookOrbitSyncClient::NETWORK_ERROR) return Result::ConnectionFailed;
  return Result::Failed;
}
}  // namespace

CrossPointPosition BookOrbitBookSync::localPosition(const EpubReaderUtils::Progress& saved) {
  CrossPointPosition position{saved.spineIndex, saved.pageNumber, std::max(1, saved.pageCount)};
  position.hasVisibleTextOffset = saved.hasVisibleTextOffset;
  position.visibleTextOffset = saved.visibleTextOffset;
  return position;
}

BookOrbitBookSync::Result BookOrbitBookSync::syncSavedBook(GfxRenderer& renderer, BookOrbitSyncReporter& reporter,
                                                           const BookOrbitSyncClient::Session& session,
                                                           const std::string& matchedHash) {
  documentHash = matchedHash;
  if (BookUpdateMigration::pending(epubPath)) BookUpdateMigration::begin(epubPath, false);
  // First visits can build the spine cache. Finish any catalog migration before reading progress.
  epub = makeUniqueNoThrow<Epub>(epubPath, "/.crosspoint");
  if (!epub || !epub->load(true, /*skipLoadingCss=*/true, Epub::XLocationLoadMode::Skip)) {
    LOG_ERR("BookOrbit", "Cannot open EPUB for library sync: %s", epubPath.c_str());
    return Result::Failed;
  }
  BookUpdateMigration::finish(*epub);
  epub->setupCacheDir();
  EpubReaderUtils::Progress saved{};
  const bool hasLocal = EpubReaderUtils::loadProgress(*epub, saved, "BookOrbit");
  const bool validLocal = hasLocal && saved.spineIndex >= 0 && saved.spineIndex < epub->getSpineItemsCount();
  epub.reset();  // leave room for TLS and the annotation stores

  KOReaderProgress remote{};
  const auto fetched = BookOrbitSyncClient::getProgress(documentHash, remote);
  if (fetched != BookOrbitSyncClient::OK && fetched != BookOrbitSyncClient::NOT_FOUND) return networkResult(fetched);
  if (reporter.wakeRequested()) return Result::Cancelled;
  const auto exchange = exchangeData(renderer, reporter, /*drainBookmarks=*/true);
  if (reporter.wakeRequested()) return Result::Cancelled;
  if (const auto error = session.interruption(); error != BookOrbitSyncClient::OK) return networkResult(error);
  if (exchange.match == BookOrbitMatch::Outdated) return Result::Outdated;
  if (exchange.match == BookOrbitMatch::Unmatched) return Result::Unmatched;
  // A progress GET can return an empty object even for an unknown document.
  // Require a positive match before creating a first position on the server.
  if (remote.progress.empty() && exchange.match != BookOrbitMatch::Matched) return Result::Failed;

  const auto position = hasLocal && !validLocal
                            ? Result::Review
                            : syncReadingPosition(renderer, reporter, remote, hasLocal ? &saved : nullptr);
  if (!exchange.complete && (position == Result::Synced || position == Result::Review || position == Result::Conflict))
    return Result::Failed;
  return position;
}

BookOrbitBookSync::Result BookOrbitBookSync::syncReadingPosition(GfxRenderer& renderer, BookOrbitSyncReporter& reporter,
                                                                 const KOReaderProgress& remote,
                                                                 const EpubReaderUtils::Progress* saved) {
  reporter.setStatus(tr(STR_SYNCING_PROGRESS));
  const bool hasRemote = !remote.progress.empty();
  // After a catalog rewrite the server may retain only a percentage. Let the user
  // compare that approximate remote position with the saved one on this copy.
  if (!hasRemote && (remote.timestamp > 0 || remote.percentage > 0)) return saved ? Result::Conflict : Result::Review;
  if (!saved) return hasRemote ? Result::Review : Result::Synced;
  const auto position = localPosition(*saved);
  const BookOrbitSmartSync::Position local{position.spineIndex, position.pageNumber, position.totalPages};
  ensureEpubLoaded();
  if (!epub) return Result::Failed;
  if (hasRemote) {
    const auto mapped = BookOrbitRemotePosition::toLocal(epub, renderer, remote, local.spineIndex, local.pageCount);
    if (!mapped.valid) return Result::Review;
    const BookOrbitSmartSync::Position other{mapped.spineIndex, mapped.pageNumber, mapped.totalPages};
    const std::string dir = BookContentId::bookStateDir(epubPath);
    switch (BookOrbitSmartSync::decide(local, other, remote.timestamp, BookOrbitSyncMarkerFile::read(dir))) {
      case BookOrbitSmartSync::Decision::AlreadySynced:
        BookOrbitSyncMarkerFile::write(dir, remote.timestamp, BookOrbitSmartSync::furtherOf(local, other));
        return Result::Synced;
      case BookOrbitSmartSync::Decision::ApplyRemote:
        return saveRemote(mapped, remote.timestamp) ? Result::Synced : Result::Failed;
      case BookOrbitSmartSync::Decision::AskConflict:
      case BookOrbitSmartSync::Decision::AskNoHistory:
        return Result::Conflict;
      case BookOrbitSmartSync::Decision::UploadLocal:
        break;
    }
  }
  const auto wire = ProgressMapper::toKOReader(epub, position);
  epub.reset();
  if (!wire.valid || wire.xpath.empty()) return Result::Review;
  if (reporter.wakeRequested()) return Result::Cancelled;
  return networkResult(uploadLocal(wire, local));
}
