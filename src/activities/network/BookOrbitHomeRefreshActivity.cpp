#include "BookOrbitHomeRefreshActivity.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>
#include <WallClock.h>

#include <algorithm>
#include <cstdio>

#include "BookOrbitCredentialStore.h"
#include "BookOrbitHomeSync.h"
#include "SdCardFontSystem.h"
#include "SilentRestart.h"
#include "activities/network/BookOrbitBackStop.h"
#include "activities/network/BookOrbitCollectionSyncActivity.h"
#include "activities/network/WifiSelectionActivity.h"
#include "activities/reader/ReaderUtils.h"
#include "activities/reader/bookorbit/BookOrbitLibrarySync.h"
#include "activities/reader/bookorbit/BookOrbitSyncActivity.h"
#include "activities/reader/bookorbit/BookOrbitSyncSimHooks.h"
#include "activities/util/ConfirmationActivity.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "network/SavedWifiConnect.h"

namespace {
constexpr unsigned long FAILURE_MESSAGE_MS = 2500;
constexpr unsigned long SUMMARY_MESSAGE_MS = 2500;
// Each repaint is an e-ink refresh the scan waits for: a few seconds apart.
constexpr unsigned long SCAN_REPAINT_MS = 2000;
constexpr int PROGRESS_BAR_HEIGHT = 16;
}  // namespace

BookOrbitHomeRefreshActivity::BookOrbitHomeRefreshActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                                           std::unique_ptr<BookOrbitSyncActivity> bookSync,
                                                           const Landing landing, const bool syncLibrary,
                                                           const bool syncCollections)
    : Activity("BookOrbitHomeRefresh", renderer, mappedInput),
      bookSync(std::move(bookSync)),
      landing(landing),
      withHome(UITheme::hasBookOrbitHome()),
      syncCollections(syncCollections) {
  if (this->bookSync) this->bookSync->runInsideHomeSync();
  if (syncLibrary) {
    library = makeUniqueNoThrow<BookOrbitLibrarySync>(
        renderer, &BookOrbitServer::stopRequested,
        BookOrbitLibrarySync::Progress{this, &BookOrbitHomeRefreshActivity::onLibraryBook});
    if (!library)
      LOG_ERR("BookOrbit", "OOM: library sync (free=%u maxAlloc=%u)", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
  }
}

BookOrbitHomeRefreshActivity::~BookOrbitHomeRefreshActivity() = default;

void BookOrbitHomeRefreshActivity::onEnter() {
  Activity::onEnter();
  // The book's screens follow its orientation; the steps around them keep to it.
  if (bookSync) ReaderUtils::applyOrientation(renderer, bookSync->screenOrientation());
  // This boot's onEnter() can run inside setup(): the scan waits for the first loop().
  scanPending = true;
  requestUpdate();
}

void BookOrbitHomeRefreshActivity::connect() {
  // The BookOrbit theme's sync also recognises books copied to the card; its offline half
  // (the Library index, the hashes) runs before Wi-Fi takes its share of the heap.
  if (withHome) {
    const BookOrbitDeviceScan::Progress progress{this, &BookOrbitHomeRefreshActivity::onScanProgress};
    const BookOrbitBackStop stop(mappedInput, TouchHeaderBackButton::headerRect(renderer, mappedInput));
    BookOrbitDeviceScan::prepare(&BookOrbitServer::stopRequested, &progress);
    if (stop.stopped()) {
      land();
      return;
    }
  }
  // The other books' list, from the card's files: before Wi-Fi too.
  if (library) {
    // Not under the scan's last step, which may still be on screen.
    if (state != State::Preparing) showStep(State::Preparing);
    library->prepare(bookSync ? bookSync->bookPath() : std::string());
  }
  // As the book sync does on its own, before Wi-Fi takes its share of the heap.
  if (bookSync || library) sdFontSystem.releaseLoadedFont(renderer);
  // What the screen says when the Wi-Fi screen hands back.
  state = State::SettingClock;
  auto wifi = std::make_unique<WifiSelectionActivity>(renderer, mappedInput);
  wifi->leaveClockToCaller();
  startActivityForResult(std::move(wifi), [this](const ActivityResult& result) {
    if (result.isCancelled) {
      land();
      return;
    }
    // Out of this callback, like the steps after it.
    clockPending = true;
  });
}

void BookOrbitHomeRefreshActivity::runClock() {
  // The sync's one request for the time: the steps after it read the date, and the book syncs
  // find the clock set (setClock() runs once per boot). The Wi-Fi screen left the clock alone,
  // so WallClock sees how far it had drifted.
  showStep(State::SettingClock);
  BookOrbitSyncEngine::setClock();
  if (bookSync) {
    bookSyncPending = true;
  } else {
    afterBook();
  }
}

void BookOrbitHomeRefreshActivity::afterBook() {
  if (library) {
    state = State::SyncingBooks;
    libraryPending = true;
    return;
  }
  afterLibrary();
}

void BookOrbitHomeRefreshActivity::afterLibrary() {
  if (syncCollections) {
    state = State::SyncingBooks;
    collectionsPending = true;
    return;
  }
  afterCollections();
}

void BookOrbitHomeRefreshActivity::runCollections() {
  auto sync = makeUniqueNoThrow<BookOrbitCollectionSyncActivity>(renderer, mappedInput, /*networkBoot=*/true,
                                                                 /*returnToReader=*/false);
  if (!sync) {
    LOG_ERR("BookOrbit", "OOM: collection sync (free=%u maxAlloc=%u)", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    afterCollections();
    return;
  }
  sync->runInsideSync();
  startActivityForResult(std::move(sync), [this](const ActivityResult& result) {
    // A failure was on its screen, and the Home can still be refreshed. Back stops the whole sync.
    if (result.isCancelled) {
      LOG_INF("BookOrbit", "Collection sync cancelled: the Home snapshot stays as it was");
      SavedWifiConnect::disconnect();
      land();
      return;
    }
    afterCollections();
  });
}

void BookOrbitHomeRefreshActivity::afterCollections() {
  if (withHome) {
    state = State::Refreshing;
    refreshPending = true;
    return;
  }
  SavedWifiConnect::disconnect();
  land();
}

void BookOrbitHomeRefreshActivity::onLibraryBook(void* context, const size_t done, const size_t total) {
  auto* self = static_cast<BookOrbitHomeRefreshActivity*>(context);
  self->booksDone = done;
  self->booksTotal = total;
  self->showStep(State::SyncingBooks);
}

void BookOrbitHomeRefreshActivity::runLibrary() {
  libraryRan = true;
  sdFontSystem.releaseForNetwork(renderer);
  showStep(State::SyncingBooks);
  {
    const BookOrbitBackStop stop(mappedInput, TouchHeaderBackButton::headerRect(renderer, mappedInput));
    library->ask();
    if (stop.stopped()) {
      cancel();
      return;
    }
  }
  offerIndex = 0;
  nextOffer();
}

void BookOrbitHomeRefreshActivity::nextOffer() {
  const auto& offers = library->offers();
  if (offerIndex >= offers.size()) {
    state = State::SyncingBooks;
    librarySyncPending = true;
    return;
  }
  if (BOOKORBIT_STORE.getDownloadReadElsewhere() || BookOrbitSyncSimHooks::downloadScripted()) {
    downloadPending = true;
    return;
  }
  if (BookOrbitSyncSimHooks::runScripted()) {
    library->skip(offerIndex++);
    nextOffer();
    return;
  }
  const BookOrbitLibrarySync::Offer& offer = offers[offerIndex];
  char body[256];
  snprintf(body, sizeof(body), tr(STR_BOOKORBIT_DOWNLOAD_OFFER_FORMAT), offer.percent);
  auto prompt = std::make_unique<ConfirmationActivity>(renderer, mappedInput, offer.title, body);
  prompt->setOptionLabels(StrId::STR_BOOKORBIT_SKIP, StrId::STR_DOWNLOAD);
  startActivityForResult(std::move(prompt), [this](const ActivityResult& result) {
    // Back skips it too: the prompt says a skipped book is not offered again.
    if (result.isCancelled) {
      library->skip(offerIndex++);
      nextOffer();
      return;
    }
    // Out of this callback: the transfer belongs on loop()'s stack.
    downloadPending = true;
  });
}

void BookOrbitHomeRefreshActivity::runDownload() {
  {
    // The render task may still be painting the step before.
    RenderLock lock(*this);
    downloadTitle = library->offers()[offerIndex].title;
    downloadDone = downloadTotal = 0;
  }
  showStep(State::Downloading);
  BookOrbitLibrarySync::DownloadResult result;
  {
    const BookOrbitBackStop stop(mappedInput, TouchHeaderBackButton::headerRect(renderer, mappedInput));
    result = library->download(offerIndex, *this);
  }
  {
    // A progress repaint may still be under way.
    RenderLock lock(*this);
    downloadTitle.clear();
  }
  if (result == BookOrbitLibrarySync::DownloadResult::Cancelled) {
    // Back during a download: no more downloads this time, nothing remembered.
    LOG_INF("BookOrbit", "Library sync: downloads cancelled");
    offerIndex = library->offers().size();
  } else {
    offerIndex++;
  }
  nextOffer();
}

void BookOrbitHomeRefreshActivity::reportProgress(const size_t downloaded, const size_t total, const bool redraw) {
  downloadDone = downloaded;
  downloadTotal = total;
  if (redraw) requestUpdate(true);
}

bool BookOrbitHomeRefreshActivity::cancelRequested() { return BookOrbitServer::stopRequested(); }

void BookOrbitHomeRefreshActivity::cancel() {
  LOG_INF("BookOrbit", "Home sync cancelled");
  SavedWifiConnect::disconnect();
  land();
}

void BookOrbitHomeRefreshActivity::finishLibrary() {
  // A prompt or a download took the screen.
  if (!library->offers().empty()) showStep(State::SyncingBooks);
  {
    const BookOrbitBackStop stop(mappedInput, TouchHeaderBackButton::headerRect(renderer, mappedInput));
    library->run();
    if (stop.stopped()) {
      cancel();
      return;
    }
  }
  const BookOrbitLibrarySync::Summary summary = library->summary();
  library.reset();

  for (std::string& line : bookLines) line.clear();
  if (summary.synced + summary.failed + summary.postponed + summary.downloaded == 0) {
    afterLibrary();
    return;
  }
  char line[96];
  snprintf(line, sizeof(line), tr(STR_BOOKORBIT_BOOKS_SYNCED_FORMAT), static_cast<int>(summary.synced),
           static_cast<int>(summary.failed));
  bookLines[0] = line;
  if (summary.postponed > 0) {
    snprintf(line, sizeof(line), tr(STR_BOOKORBIT_BOOKS_POSTPONED_FORMAT), static_cast<int>(summary.postponed));
    bookLines[1] = line;
  }
  if (summary.downloaded > 0) {
    snprintf(line, sizeof(line), tr(STR_BOOKORBIT_BOOKS_DOWNLOADED_FORMAT), static_cast<int>(summary.downloaded));
    bookLines[2] = line;
  }
  // Held for a moment before the Home's refresh or the restart.
  state = State::BooksSummary;
  summaryAt = millis();
  requestUpdate();
}

void BookOrbitHomeRefreshActivity::runBookSync() {
  bookSyncRan = true;
  startActivityForResult(std::move(bookSync), [this](const ActivityResult& result) {
    // As after the sleep sync (BookOrbitSleepSyncActivity::loop()): a book that failed to
    // sync leaves the Home snapshot and the card as they were, or the tile would date as
    // done a sync whose progress never reached the server. The sync's screen said so. A book
    // the server's library lacks is not reported as one: no sync will ever take its position.
    if (result.isCancelled) {
      LOG_INF("BookOrbit", "Book sync failed or cancelled: the Home snapshot stays as it was");
      SavedWifiConnect::disconnect();
      land();
      return;
    }
    afterBook();
  });
}

void BookOrbitHomeRefreshActivity::land() {
  // A scripted sync ends here, past the steps that follow the book's.
  if (bookSyncRan || libraryRan || syncCollections)
    BookOrbitSyncSimHooks::endRunIfScripted(withHome ? "Home sync" : "Library sync");
  if (landing == Landing::Reader) {
    silentRestartToReader();
  } else {
    silentRestart();
  }
}

void BookOrbitHomeRefreshActivity::showStep(const State step) {
  state = step;
  if (requestUpdateAndWait() != RequestUpdateResult::Rendered) {
    LOG_ERR("BookOrbit", "Home refresh step %d could not be shown", static_cast<int>(step));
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

void BookOrbitHomeRefreshActivity::runRefresh() {
  sdFontSystem.releaseForNetwork(renderer);
  showStep(State::Refreshing);

  // The snapshot's age and the reading days depend on the date, set after Wi-Fi (runClock()).
  WallClock::checkpoint();

  const BookOrbitBackStop stop(mappedInput, TouchHeaderBackButton::headerRect(renderer, mappedInput));
  BookOrbitHomeSync home(renderer, &BookOrbitServer::stopRequested);
  const BookOrbitDeviceScan::Progress progress{this, &BookOrbitHomeRefreshActivity::onScanProgress};
  const bool refreshed = home.refreshAndScan(&progress);
  if (stop.stopped()) {
    cancel();
    return;
  }
  if (refreshed) setScanSummary(home.scanSummary());

  SavedWifiConnect::disconnect();
  home.markFinishedBooks();

  if (home.hasPendingCovers()) {
    showStep(State::DecodingCovers);
    home.decodeCovers();
  }
  LOG_INF("BookOrbit", "Home refresh over (ok=%d, free=%u maxAlloc=%u)", refreshed, ESP.getFreeHeap(),
          ESP.getMaxAllocHeap());
  if (refreshed && summaryLines[0].empty()) {
    land();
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
  if (scanPending) {
    scanPending = false;
    connect();
    return;
  }
  if (clockPending) {
    clockPending = false;
    runClock();
    return;
  }
  if (bookSyncPending) {
    bookSyncPending = false;
    runBookSync();
    return;
  }
  if (libraryPending) {
    libraryPending = false;
    runLibrary();
    return;
  }
  if (downloadPending) {
    downloadPending = false;
    runDownload();
    return;
  }
  if (librarySyncPending) {
    librarySyncPending = false;
    finishLibrary();
    return;
  }
  if (collectionsPending) {
    collectionsPending = false;
    runCollections();
    return;
  }
  if (refreshPending) {
    refreshPending = false;
    runRefresh();
    return;
  }
  if (state == State::Failed && millis() - failedAt >= FAILURE_MESSAGE_MS) land();
  if (state == State::ScanSummary && millis() - summaryAt >= SUMMARY_MESSAGE_MS) land();
  if (state == State::BooksSummary && millis() - summaryAt >= SUMMARY_MESSAGE_MS) afterLibrary();
}

void BookOrbitHomeRefreshActivity::render(RenderLock&&) {
  char line[96];
  const char* status = tr(STR_LOADING);
  const std::string* lines = nullptr;
  size_t lineCount = 2;
  size_t done = 0;
  size_t total = 0;
  // "N / M" above the bar; a download's bar says it with the percentage it draws itself.
  bool countAbove = true;
  // The steps a BookOrbitBackStop watches over.
  const bool cancellable = state == State::Scanning || state == State::SyncingBooks || state == State::Downloading ||
                           state == State::Refreshing || state == State::DecodingCovers;
  switch (state) {
    case State::Preparing:
      status = tr(STR_BOOKORBIT_FINDING_BOOKS);
      break;
    case State::SettingClock:
      status = tr(STR_SYNCING_TIME);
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
    case State::SyncingBooks:
      status = tr(STR_BOOKORBIT_SYNCING_BOOKS);
      done = booksDone;
      total = booksTotal;
      break;
    case State::Downloading:
      status = tr(STR_DOWNLOADING);
      lines = &downloadTitle;
      lineCount = 1;
      done = downloadDone;
      total = downloadTotal;
      countAbove = false;
      break;
    case State::BooksSummary:
      status = tr(STR_BOOKORBIT_BOOKS_SYNCED);
      lines = bookLines;
      lineCount = 3;
      break;
    case State::Refreshing:
      status = tr(STR_HOME_FETCHING_STATS);
      break;
    case State::DecodingCovers:
      status = tr(STR_HOME_PREPARING_COVERS);
      lines = summaryLines;
      break;
    case State::ScanSummary:
      status = tr(STR_BOOKORBIT_SCAN_DONE);
      lines = summaryLines;
      break;
    case State::Failed:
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
  if (cancellable && mappedInput.hasTouchHardware()) {
    TouchHeaderBackButton::draw(renderer, TouchHeaderBackButton::headerRect(renderer, mappedInput),
                                tr(STR_BOOKORBIT_SYNC), /*readerContext=*/false);
  } else {
    GUI.drawHeader(renderer, Rect{screen.x, screen.y + metrics.topPadding, screen.width, metrics.headerHeight},
                   tr(STR_BOOKORBIT_SYNC));
  }
  if (cancellable && !mappedInput.hasTouchHardware()) {
    const auto labels = mappedInput.mapLabels(tr(STR_CANCEL), "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  }
  int y = screen.y + screen.height / 2 - 40;
  y += UITheme::drawCenteredWrappedText(renderer, text, UI_10_FONT_ID, y, status, 3, true, EpdFontFamily::BOLD) + gap;
  // Above the bar, as the catalog's download screen has the title: the theme's bar writes its
  // percentage just under itself, where a line would overlap it.
  for (size_t i = 0; lines != nullptr && i < lineCount; i++) {
    if (lines[i].empty()) continue;
    y += UITheme::drawCenteredWrappedText(renderer, text, UI_10_FONT_ID, y, lines[i].c_str(), 3) + gap;
  }
  if (total > 0) {
    if (countAbove) {
      snprintf(line, sizeof(line), "%u / %u", static_cast<unsigned>(done), static_cast<unsigned>(total));
      UITheme::drawCenteredText(renderer, screen, UI_10_FONT_ID, y, line);
      y += lineHeight + gap;
    }
    const int barWidth = screen.width / 2;
    GUI.drawProgressBar(renderer, Rect{screen.x + (screen.width - barWidth) / 2, y, barWidth, PROGRESS_BAR_HEIGHT},
                        done, total);
  }
  renderer.displayBuffer();
}
