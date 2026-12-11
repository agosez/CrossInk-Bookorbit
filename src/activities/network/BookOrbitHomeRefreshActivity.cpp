#include "BookOrbitHomeRefreshActivity.h"

#include <Arduino.h>
#include <Epub.h>
#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <HalClock.h>
#include <I18n.h>
#include <KOReaderDocumentId.h>
#include <Logging.h>
#include <Memory.h>
#include <Serialization.h>
#include <Utf8.h>
#include <WallClock.h>
#include <WiFi.h>

#include <algorithm>
#include <cstdio>

#include "BookOrbitDownloadIndex.h"
#include "BookOrbitHomeStore.h"
#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "SdCardFontSystem.h"
#include "SilentRestart.h"
#include "activities/network/WifiSelectionActivity.h"
#include "activities/reader/bookorbit/BookOrbitSyncActivity.h"
#include "components/ProgressSyncComparison.h"
#include "components/TouchActionButtons.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "components/themes/bookorbit/BookOrbitHomeCovers.h"
#include "fontIds.h"
#include "network/SavedWifiConnect.h"

namespace {
constexpr unsigned long FAILURE_MESSAGE_MS = 2500;
constexpr unsigned long SUMMARY_MESSAGE_MS = 2500;
// Each repaint is an e-ink refresh the scan waits for: a few seconds apart.
constexpr unsigned long SCAN_REPAINT_MS = 2000;
constexpr char DOWNLOADS_PATH[] = "/.crosspoint/bookorbit_sync_downloads.tmp";
constexpr char ISSUE_PATH[] = "/.crosspoint/bookorbit_sync_issues.tmp";
constexpr int PROGRESS_BAR_HEIGHT = 16;

std::string syncBookTitle(const std::string& path) {
  std::string title;
  std::string author;
  auto epub = makeUniqueNoThrow<Epub>(path, "/.crosspoint");
  if (!epub || !epub->loadMetadata(title, author)) {
    LOG_ERR("BookOrbit", "Cannot read EPUB title for %s", path.c_str());
  } else if (!title.empty()) {
    // Keep one bounded title in memory while reviewing results.
    if (title.size() > UINT8_MAX) title.resize(utf8SafeTruncateBuffer(title.data(), UINT8_MAX));
    return title;
  }
  const size_t start = path.find_last_of('/') + 1;
  return path.substr(start, path.size() > start + 5 ? path.size() - start - 5 : std::string::npos);
}

TouchActionButtons::Layout issueButtons(const GfxRenderer& renderer, bool canUpdate) {
  auto& theme = UITheme::getInstance();
  const auto safe = theme.getScreenSafeArea(renderer, false, false);
  return ProgressSyncComparison::actionLayout(renderer, safe, theme.getMetrics(), true, canUpdate ? 2 : 1);
}
}  // namespace

BookOrbitHomeRefreshActivity* BookOrbitHomeRefreshActivity::activeBatch = nullptr;

bool BookOrbitHomeRefreshActivity::batchCancelled() { return activeBatch && activeBatch->wakeRequested(); }

void BookOrbitHomeRefreshActivity::onEnter() {
  Activity::onEnter();
  // This boot's onEnter() can run inside setup(): the scan waits for the first loop().
  if (syncBooks) activeBatch = this;
  scanPending = true;
  requestUpdate();
}

void BookOrbitHomeRefreshActivity::connect() {
  // The BookOrbit theme's sync also recognises books copied to the card; its offline half
  // (the Library index, the hashes) runs before Wi-Fi takes its share of the heap.
  const BookOrbitDeviceScan::Progress progress{this, &BookOrbitHomeRefreshActivity::onScanProgress};
  if (syncBooks) {
    if (!prepareDownloads()) {
      resultLabel = cancelled ? StrId::STR_BOOKORBIT_SYNC_CANCELLED : StrId::STR_SYNC_FAILED_MSG;
      waitForBackRelease = cancelled;
      showStep(State::BookSummary);
      return;
    }
    if (!totalBooks) {
      resultLabel = StrId::STR_NO_ENTRIES;
      showStep(State::BookSummary);
      return;
    }
    WallClock::now(epochBeforeWifi);
    wifiSelectionAt = millis();
  } else {
    BookOrbitDeviceScan::prepare(nullptr, &progress);
  }
  state = State::Connecting;
  startActivityForResult(std::make_unique<WifiSelectionActivity>(renderer, mappedInput),
                         [this](const ActivityResult& result) {
                           if (result.isCancelled) {
                             if (syncBooks) {
                               resultLabel = StrId::STR_BOOKORBIT_SYNC_CANCELLED;
                               waitForBackRelease = true;
                               showStep(State::BookSummary);
                             } else {
                               silentRestart();
                             }
                             return;
                           }
                           // Out of this callback: the session belongs on loop()'s stack.
                           refreshPending = true;
                         });
}

void BookOrbitHomeRefreshActivity::showStep(const State step) {
  {
    RenderLock lock(*this);
    if (step == State::SyncBooks) bookPhase = nullptr;
    state = step;
  }
  if (requestUpdateAndWait() != RequestUpdateResult::Rendered) {
    LOG_ERR("BookOrbit", "Home refresh step %d could not be shown", static_cast<int>(step));
  }
  if (step == State::BookSummary) {
    if (downloads) {
      downloads.close();
      Storage.remove(DOWNLOADS_PATH);
    }
    summaryAt = millis();
  }
}

void BookOrbitHomeRefreshActivity::onScanProgress(void* context, const BookOrbitDeviceScan::Step step,
                                                  const size_t done, const size_t total) {
  auto* self = static_cast<BookOrbitHomeRefreshActivity*>(context);
  const bool newStep = self->state != State::Scanning || step != self->scanStep;
  if (!newStep && millis() - self->scanPaintedAt < SCAN_REPAINT_MS) return;
  self->scanStep = step;
  self->scanDone = done;
  self->scanTotal = total;
  self->showStep(State::Scanning);
  // Counted from the end of the paint, so a slow panel still leaves the scan most of the time.
  self->scanPaintedAt = millis();
}

void BookOrbitHomeRefreshActivity::setScanSummary(const BookOrbitDeviceScan::Summary& summary) {
  summaryLines[0].clear();
  summaryLines[1].clear();
  if (summary.recognised == 0) return;
  char line[96];
  snprintf(line, sizeof(line), tr(STR_BOOKORBIT_SCAN_RESULT_FORMAT), static_cast<int>(summary.recognised),
           static_cast<int>(summary.moved));
  summaryLines[0] = line;
  if (summary.duplicates > 0) {
    snprintf(line, sizeof(line), tr(STR_BOOKORBIT_SCAN_DUPLICATES_FORMAT), static_cast<int>(summary.duplicates));
    summaryLines[1] = line;
  }
}

bool BookOrbitHomeRefreshActivity::cancelRequested() {
  return wakeRequested();
}

void BookOrbitHomeRefreshActivity::reportProgress(size_t downloaded, size_t total, bool redraw) {
  if (!redraw) return;
  {
    RenderLock lock(*this);
    transferDone = downloaded;
    transferTotal = total;
  }
  // The transfer blocks loop(), so notify the render task while the download is running.
  requestUpdate(true);
}

void BookOrbitHomeRefreshActivity::setStatus(const char* status) {
  {
    RenderLock lock(*this);
    bookPhase = status;
  }
  requestUpdate(true);
}

bool BookOrbitHomeRefreshActivity::backRequested() const {
  return mappedInput.wasReleased(MappedInputManager::Button::Back) ||
         TouchHeaderBackButton::wasTapped(mappedInput, renderer);
}

bool BookOrbitHomeRefreshActivity::wakeRequested() const {
  mappedInput.update();
  if (mappedInput.isPressed(MappedInputManager::Button::Back) || backRequested()) cancelled = true;
  return cancelled;
}

void BookOrbitHomeRefreshActivity::onExit() {
  if (activeBatch == this) activeBatch = nullptr;
  downloads.close();
  issues.close();
  if (syncBooks) {
    Storage.remove(DOWNLOADS_PATH);
    Storage.remove(ISSUE_PATH);
    if (WiFi.status() == WL_CONNECTED) SavedWifiConnect::disconnect();
  }
  Activity::onExit();
}

bool BookOrbitHomeRefreshActivity::prepareDownloads() {
  // Updating a book rewrites the download index. Keep a stable worklist on SD so
  // resuming after Update reads the next book, even on a card with thousands of downloads.
  downloads = Storage.open(DOWNLOADS_PATH, O_RDWR | O_CREAT | O_TRUNC);
  const auto append = [](int64_t bookId, const std::string& path, void* context) {
    auto& self = *static_cast<BookOrbitHomeRefreshActivity*>(context);
    if (self.wakeRequested()) return false;
    if (!FsHelpers::hasEpubExtension(path)) return true;
    if (!serialization::tryWritePod(self.downloads, bookId) || !serialization::tryWriteString(self.downloads, path))
      return false;
    ++self.totalBooks;
    return true;
  };
  const bool ok = downloads && BookOrbitDownloadIndex::forEachExisting(append, this) && downloads.seekSet(0);
  if (!ok && !cancelled) LOG_ERR("BookOrbit", "Cannot prepare indexed downloads for sync");
  return ok;
}

bool BookOrbitHomeRefreshActivity::syncLibrary() {
  using Result = BookOrbitBookSync::Result;
  BookOrbitSyncClient::Session session(&batchCancelled);
  while (visited < totalBooks && !wakeRequested() && resultLabel == StrId::STR_COMPLETE) {
    if (!serialization::tryReadPod(downloads, issueBookId) ||
        !serialization::tryReadString(downloads, issuePath, 256) || issuePath.empty()) {
      LOG_ERR("BookOrbit", "Cannot read sync worklist entry");
      resultLabel = StrId::STR_SYNC_FAILED_MSG;
      break;
    }
    auto title = syncBookTitle(issuePath);
    {
      RenderLock lock(*this);
      ++visited;
      currentTitle = std::move(title);
    }
    showStep(State::SyncBooks);
    issueHash = KOReaderDocumentId::calculate(issuePath);
    Result result = Result::Failed;
    if (!issueHash.empty()) {
      BookOrbitSyncClient::FileMatch match;
      const auto error = BookOrbitSyncClient::matchFile(SETTINGS.getEffectiveDeviceName(), issueHash, match);
      if (error != BookOrbitSyncClient::OK) {
        LOG_ERR("BookOrbit", "Match check failed (error=%d, http=%d)", static_cast<int>(error),
                BookOrbitSyncClient::lastHttpCode);
        if (error == BookOrbitSyncClient::AUTH_FAILED || BookOrbitSyncClient::lastHttpCode == 403)
          resultLabel = StrId::STR_AUTH_FAILED;
        else if (error == BookOrbitSyncClient::NETWORK_ERROR)
          resultLabel = StrId::STR_CONNECTION_FAILED;
        else
          resultLabel = StrId::STR_SYNC_FAILED_MSG;
        break;
      }
      issueFileId = match.fileId;
      if (match.bookId != issueBookId || !match.bookId)
        result = Result::Unmatched;
      else if (!match.positionCompatible)
        result = Result::Outdated;
      else
        result = syncCurrentCopy(session);
    }
    if (result == Result::Outdated || result == Result::Conflict) {
      LOG_INF("BookOrbit", "Pausing library sync for %s (result=%d)", currentTitle.c_str(), static_cast<int>(result));
      showStep(result == Result::Outdated ? State::OfferUpdate : State::ReviewPosition);
      return false;
    }
    if (!recordBookResult(result)) break;
  }
  if (resultLabel == StrId::STR_COMPLETE && !synced && !skipped && !failed) resultLabel = StrId::STR_NO_ENTRIES;
  if (cancelled) resultLabel = StrId::STR_BOOKORBIT_SYNC_CANCELLED;

  LOG_INF("BookOrbit", "Library sync finished: %u synced, %u skipped, %u failed", synced, skipped, failed);
  return true;
}

bool BookOrbitHomeRefreshActivity::recordBookResult(BookOrbitBookSync::Result result) {
  using Result = BookOrbitBookSync::Result;
  if (result == Result::Cancelled) return false;
  // An input poll after the last request may see Back just after this book completed.
  if (cancelled && result != Result::Synced) return false;
  if (result == Result::Synced) {
    ++synced;
    return true;
  }
  StrId reason = StrId::STR_SYNC_FAILED_MSG;
  switch (result) {
    case Result::Conflict:
    case Result::Review:
      reason = StrId::STR_BOOKORBIT_REVIEW_PROGRESS;
      ++skipped;
      break;
    case Result::Outdated:
      reason = StrId::STR_BOOKORBIT_COPY_OUTDATED;
      ++skipped;
      break;
    case Result::Unmatched:
      reason = StrId::STR_NOT_FOUND;
      ++skipped;
      break;
    default:
      ++failed;
      break;
  }
  LOG_INF("BookOrbit", "Library sync: %s needs attention (result=%d)", currentTitle.c_str(), static_cast<int>(result));
  if ((!issues && !Storage.openFileForWrite("BookOrbit", ISSUE_PATH, issues)) ||
      !serialization::tryWritePod(issues, reason) || !serialization::tryWriteString(issues, currentTitle)) {
    LOG_ERR("BookOrbit", "Cannot write library sync results");
    resultLabel = StrId::STR_SYNC_FAILED_MSG;
    return false;
  }
  ++issueCount;
  if (result == Result::AuthFailed || result == Result::ConnectionFailed || WiFi.status() != WL_CONNECTED) {
    resultLabel = result == Result::AuthFailed ? StrId::STR_AUTH_FAILED : StrId::STR_CONNECTION_FAILED;
    return false;
  }
  return true;
}

void BookOrbitHomeRefreshActivity::nextIssue() {
  if (issueNumber >= issueCount) return;
  if (!issueNumber) {
    issues.close();
    if (!Storage.openFileForRead("BookOrbit", ISSUE_PATH, issues)) {
      RenderLock lock(*this);
      issueCount = 0;
      resultLabel = StrId::STR_SYNC_FAILED_MSG;
      return;
    }
  }
  std::string title;
  StrId reason;
  if (!serialization::tryReadPod(issues, reason) || !serialization::tryReadString(issues, title, UINT8_MAX) ||
      title.empty()) {
    LOG_ERR("BookOrbit", "Cannot read library sync result");
    issues.close();
    RenderLock lock(*this);
    issueNumber = issueCount = 0;
    return;
  }
  RenderLock lock(*this);
  issueReason = reason;
  currentTitle = std::move(title);
  ++issueNumber;
}

void BookOrbitHomeRefreshActivity::continueAfterDecision(BookOrbitBookSync::Result result) {
  recordBookResult(result);
  refreshPending = true;
}

void BookOrbitHomeRefreshActivity::reviewPosition() {
  using Result = BookOrbitBookSync::Result;
  auto dialog = makeUniqueNoThrow<BookOrbitSyncActivity>(renderer, mappedInput, issuePath, issueHash, currentTitle);
  if (!dialog) {
    LOG_ERR("BookOrbit", "Could not allocate the position review dialog");
    continueAfterDecision(Result::Failed);
    return;
  }
  startActivityForResult(std::move(dialog), [this](const ActivityResult& result) {
    const auto* sync = std::get_if<ProgressSyncResult>(&result.data);
    if (sync && sync->success)
      continueAfterDecision(Result::Synced);
    else if (result.isCancelled || (sync && sync->skipped))
      continueAfterDecision(Result::Conflict);
    else
      continueAfterDecision(Result::Failed);
  });
}

BookOrbitBookSync::Result BookOrbitHomeRefreshActivity::syncUpdatedCopy() {
  using Result = BookOrbitBookSync::Result;
  {
    BookOrbitBookDetail detail;
    if (!BookOrbitCatalogClient::fetchBookDetail(issueBookId, detail)) return Result::Failed;
    const auto* file = BookOrbitCatalogDownload::findEpubFile(detail, issueFileId);
    if (!file) {
      LOG_ERR("BookOrbit", "No matching EPUB in the book detail");
      return Result::Failed;
    }
    BookOrbitCatalogDownload::ExpectedCopy expected{issuePath, issueHash, file->fileHash};
    if (BookOrbitCatalogDownload::transfer(issueBookId, file->id, file->downloadVariant, expected.path, *this, &expected) !=
        HttpDownloader::OK)
      return Result::Failed;
  }
  showStep(State::SyncBooks);
  issueHash = KOReaderDocumentId::calculate(issuePath);
  if (issueHash.empty()) {
    LOG_ERR("BookOrbit", "Cannot identify updated EPUB at %s", issuePath.c_str());
    return Result::Failed;
  }
  BookOrbitSyncClient::Session session(&batchCancelled);
  return syncCurrentCopy(session);
}

BookOrbitBookSync::Result BookOrbitHomeRefreshActivity::syncCurrentCopy(const BookOrbitSyncClient::Session& session) {
  auto book = makeUniqueNoThrow<BookOrbitBookSync>(issuePath);
  if (!book) {
    LOG_ERR("BookOrbit", "Could not allocate sync state for %s", issuePath.c_str());
    return BookOrbitBookSync::Result::Failed;
  }
  return book->syncSavedBook(renderer, *this, session, issueHash);
}

void BookOrbitHomeRefreshActivity::updateBook() {
  using Result = BookOrbitBookSync::Result;
  cancelled = false;
  transferDone = transferTotal = 0;
  showStep(State::UpdatingBook);
  const auto result = syncUpdatedCopy();
  if (result == Result::Conflict) {
    showStep(State::ReviewPosition);
    return;
  }
  continueAfterDecision(result == Result::Outdated ? Result::Failed : result);
}

void BookOrbitHomeRefreshActivity::runRefresh() {
  if (syncBooks) {
    if (!visited) {
      sdFontSystem.releaseForNetwork(renderer);
      if (halClock.isAvailable()) halClock.syncSystemTimeFromNTP();
      WallClock::markNtpSynced(epochBeforeWifi + (millis() - wifiSelectionAt) / 1000);
      WiFi.setSleep(false);
    }
    if (!syncLibrary()) return;
    issues.close();
    SavedWifiConnect::disconnect();
    if (cancelled) resultLabel = StrId::STR_BOOKORBIT_SYNC_CANCELLED;
    waitForBackRelease = cancelled;
    nextIssue();
    showStep(State::BookSummary);
    return;
  }

  sdFontSystem.releaseForNetwork(renderer);
  showStep(State::Refreshing);

  // The snapshot's age and the reading days depend on the date. WifiSelectionActivity has
  // just set the system clock on a board without a clock chip; a board with one only asks
  // NTP once, so its system clock is set here.
  if (halClock.isAvailable()) halClock.syncSystemTimeFromNTP();
  WallClock::checkpoint();

  // On the heap: the loop task's stack holds the TLS session.
  const auto plan = makeUniqueNoThrow<BookOrbitHomeStore::CoverPlan>();
  if (!plan) LOG_ERR("BookOrbit", "Cannot allocate the Home plan");
  if (plan) BookOrbitHomeCovers::forSync(renderer, SETTINGS.shouldTrackReadingStats(), *plan);
  const bool refreshed = plan && BookOrbitHomeStore::refresh(nullptr, *plan);
  if (refreshed) {
    const BookOrbitDeviceScan::Progress progress{this, &BookOrbitHomeRefreshActivity::onScanProgress};
    setScanSummary(BookOrbitDeviceScan::run(nullptr, &progress));
  }

  SavedWifiConnect::disconnect();

  if (refreshed && BookOrbitHomeStore::hasPendingCovers(*plan)) {
    showStep(State::DecodingCovers);
    BookOrbitHomeStore::decodePendingCovers(nullptr, *plan);
  }
  LOG_INF("BookOrbit", "Home refresh over (ok=%d, free=%u maxAlloc=%u)", refreshed, ESP.getFreeHeap(),
          ESP.getMaxAllocHeap());
  if (refreshed && summaryLines[0].empty()) {
    silentRestart();
    return;
  }
  if (refreshed) {
    // Books moved or deleted on the card: say so before Home shows them in their new place.
    LOG_INF("BookOrbit", "Home refresh: showing the card scan's summary");
    state = State::ScanSummary;
    summaryAt = millis();
  } else {
    state = State::Failed;
    failedAt = millis();
  }
  requestUpdate();
}

void BookOrbitHomeRefreshActivity::loop() {
  if (needsNetworkBoot && scanPending) {
    scanPending = false;
    if (!silentRestartToNetwork(NetworkBootTarget::BOOKORBIT_HOME_REFRESH, payload)) {
      failedAt = millis();
      showStep(State::Failed);
    }
    return;
  }
  if (scanPending) {
    scanPending = false;
    connect();
    return;
  }
  if (refreshPending) {
    refreshPending = false;
    runRefresh();
    return;
  }
  if (state == State::ReviewPosition) {
    reviewPosition();
    return;
  }
  if (state == State::BookSummary || state == State::OfferUpdate) {
    const bool offer = state == State::OfferUpdate;
    const bool moreIssues = issueNumber < issueCount;
    const bool timedOut = !offer && !moreIssues && millis() - summaryAt >= SUMMARY_MESSAGE_MS;
    if (waitForBackRelease && !timedOut) {
      waitForBackRelease = mappedInput.isPressed(MappedInputManager::Button::Back);
      return;
    }
    int x, y;
    const int tapped = (offer || moreIssues) && mappedInput.wasScreenTapped(x, y)
                           ? TouchActionButtons::indexAt(issueButtons(renderer, offer), x, y)
                           : -1;
    const bool confirm = mappedInput.wasReleased(MappedInputManager::Button::Confirm) || tapped == 0;
    const bool down = mappedInput.wasReleased(MappedInputManager::Button::Down);
    if (offer) {
      if (confirm)
        updateBook();
      else if (tapped == 1 || down)
        continueAfterDecision(BookOrbitBookSync::Result::Outdated);
      else if (backRequested()) {
        cancelled = true;
        refreshPending = true;
      }
    } else if (timedOut || backRequested()) {
      issues.close();
      Storage.remove(ISSUE_PATH);
      silentRestart();
    } else if ((confirm || down) && moreIssues) {
      nextIssue();
      showStep(State::BookSummary);
    }
    return;
  }
  if (state == State::Failed && millis() - failedAt >= FAILURE_MESSAGE_MS) silentRestart();
  if (state == State::ScanSummary && millis() - summaryAt >= SUMMARY_MESSAGE_MS) silentRestart();
}

void BookOrbitHomeRefreshActivity::render(RenderLock&&) {
  char line[320];  // Localized summary counts can exceed 100 UTF-8 bytes.
  const char* phase = nullptr;
  const char* status = tr(STR_LOADING);
  bool showSummary = false;
  size_t done = 0;
  size_t total = 0;
  switch (state) {
    case State::OfferUpdate:
      status = tr(STR_BOOKORBIT_COPY_OUTDATED);
      break;
    case State::ReviewPosition:
    case State::SyncBooks:
      phase = state == State::ReviewPosition ? tr(STR_BOOKORBIT_REVIEW_PROGRESS) : bookPhase;
      if (!phase) phase = tr(STR_SYNCING_CARD_BOOKS);
      status = currentTitle.empty() ? tr(STR_SYNCING_CARD_BOOKS) : currentTitle.c_str();
      done = visited;
      total = totalBooks;
      break;
    case State::BookSummary:
      status = I18N.get(resultLabel);
      showSummary = true;
      break;
    case State::Connecting:
      break;
    case State::Scanning:
      switch (scanStep) {
        case BookOrbitDeviceScan::Step::ReadingCard:
          status = tr(STR_LIBRARY_SCANNING);
          if (scanDone > 0) {
            snprintf(line, sizeof(line), tr(STR_LIBRARY_SCAN_COUNT), static_cast<unsigned>(scanDone));
            status = line;
          }
          break;
        case BookOrbitDeviceScan::Step::SortingCard:
          status = tr(STR_LIBRARY_ORGANIZING);
          break;
        case BookOrbitDeviceScan::Step::Hashing:
          status = tr(STR_BOOKORBIT_SCAN_FINDING);
          done = scanDone;
          total = scanTotal;
          break;
        case BookOrbitDeviceScan::Step::Filing:
          status = tr(STR_BOOKORBIT_SCAN_FILING);
          done = scanDone;
          total = scanTotal;
          break;
      }
      break;
    case State::UpdatingBook:
      status = currentTitle.c_str();
      phase = tr(STR_UPDATING);
      done = transferDone;
      total = transferTotal;
      break;
    case State::Refreshing:
      status = tr(STR_HOME_FETCHING_STATS);
      break;
    case State::DecodingCovers:
      status = tr(STR_HOME_PREPARING_COVERS);
      showSummary = true;
      break;
    case State::ScanSummary:
      status = tr(STR_BOOKORBIT_SCAN_DONE);
      showSummary = true;
      break;
    case State::Failed:
      showSummary = true;
      status = tr(STR_BOOKORBIT_CATALOG_ERROR);
      break;
  }

  // The book sync's layout: title band, then the step around the middle of the screen,
  // wrapped rather than cut at the screen's edges.
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect screen = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  const Rect text{screen.x + metrics.contentSidePadding, screen.y,
                  std::max(1, screen.width - metrics.contentSidePadding * 2), screen.height};
  const int gap = metrics.verticalSpacing;
  const int lineHeight = renderer.getLineHeight(UI_10_FONT_ID);
  renderer.clearScreen();
  const auto header = syncBooks ? StrId::STR_BOOKORBIT_SYNC_ALL : StrId::STR_BOOKORBIT_SYNC;
  if (syncBooks && mappedInput.hasTouchHardware()) {
    TouchHeaderBackButton::draw(renderer, TouchHeaderBackButton::headerRect(renderer, mappedInput), I18N.get(header),
                                false);
  } else {
    GUI.drawHeader(renderer, Rect{screen.x, screen.y + metrics.topPadding, screen.width, metrics.headerHeight},
                   I18N.get(header));
  }
  int y = (state == State::BookSummary || state == State::OfferUpdate)
              ? TouchHeaderBackButton::contentTop(renderer, mappedInput, screen.y) + gap
              : screen.y + screen.height / 2 - 40;
  if (phase) {
    // A three-line title can extend one line below its center. Keep the two phase lines
    // below it reserved even before the first status arrives so the bar stays in place.
    UITheme::drawCenteredWrappedTextAtCenter(renderer, text, UI_10_FONT_ID, y, status, 3, true, EpdFontFamily::BOLD);
    y += 2 * lineHeight + gap;
    constexpr int phaseLines = 2;
    UITheme::drawCenteredWrappedText(renderer, text, UI_10_FONT_ID, y, phase, phaseLines);
    y += phaseLines * lineHeight + gap;
  } else {
    y += UITheme::drawCenteredWrappedText(renderer, text, UI_10_FONT_ID, y, status, 3, true, EpdFontFamily::BOLD) + gap;
  }
  if (state == State::OfferUpdate) {
    UITheme::drawCenteredWrappedText(renderer, text, UI_10_FONT_ID, y, currentTitle.c_str(), 3);
  }
  if (total > 0) {
    snprintf(line, sizeof(line), "%u / %u", static_cast<unsigned>(done), static_cast<unsigned>(total));
    UITheme::drawCenteredText(renderer, screen, UI_10_FONT_ID, y, line);
    y += lineHeight + gap;
    const int barWidth = screen.width / 2;
    GUI.drawProgressBar(renderer, Rect{screen.x + (screen.width - barWidth) / 2, y, barWidth, PROGRESS_BAR_HEIGHT},
                        done, total);
    y += PROGRESS_BAR_HEIGHT + gap;
  }
  for (const std::string& summary : summaryLines) {
    if (!showSummary || summary.empty()) continue;
    y += UITheme::drawCenteredWrappedText(renderer, text, UI_10_FONT_ID, y, summary.c_str(), 3) + gap;
  }
  if (state == State::BookSummary) {
    if (visited < totalBooks) {
      snprintf(line, sizeof(line), "%u / %u", static_cast<unsigned>(visited), static_cast<unsigned>(totalBooks));
      UITheme::drawCenteredText(renderer, screen, UI_10_FONT_ID, y, line);
      y += lineHeight + gap;
    }
    snprintf(line, sizeof(line), tr(STR_FOLDER_SYNC_COUNTS), synced, skipped, failed);
    y += UITheme::drawCenteredWrappedText(renderer, text, UI_10_FONT_ID, y, line, 2) + gap;
    if (issueNumber) {
      snprintf(line, sizeof(line), "%u / %u", issueNumber, issueCount);
      UITheme::drawCenteredText(renderer, screen, UI_10_FONT_ID, y, line);
      y += lineHeight + gap;
      y += UITheme::drawCenteredWrappedText(renderer, text, UI_10_FONT_ID, y, currentTitle.c_str(), 2) + gap;
      UITheme::drawCenteredWrappedText(renderer, text, UI_10_FONT_ID, y, I18N.get(issueReason), 2);
    }
  }
  const bool offer = state == State::OfferUpdate;
  const bool summary = state == State::BookSummary;
  const bool moreIssues = summary && issueNumber < issueCount;
  const char* primary = offer ? tr(STR_UPDATE) : moreIssues ? tr(STR_NEXT_FIELD) : "";
  if ((offer || moreIssues) && mappedInput.hasTouchHardware()) {
    const char* labels[] = {primary, tr(STR_SKIP_BOOK)};
    TouchActionButtons::draw(renderer, issueButtons(renderer, offer), labels, 0);
  } else if (syncBooks && !mappedInput.hasTouchHardware()) {
    const auto labels =
        mappedInput.mapLabels(summary ? tr(STR_BACK) : tr(STR_CANCEL), primary, "", offer ? tr(STR_SKIP_BOOK) : "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  }
  renderer.displayBuffer();
}
