#pragma once

#include <HalStorage.h>
#include <I18n.h>

#include <string>

#include "BookOrbitDeviceScan.h"
#include "SilentRestart.h"
#include "activities/Activity.h"
#include "activities/browser/bookorbit/BookOrbitCatalogDownload.h"
#include "activities/reader/bookorbit/BookOrbitBookSync.h"
#include "activities/reader/bookorbit/BookOrbitSyncReporter.h"

/**
 * The Home tile refreshes the BookOrbit snapshot and files newly recognised books.
 * BookOrbit: Sync All uses the same network boot for reading data alone.
 */
class BookOrbitHomeRefreshActivity final : public Activity,
                                           private BookOrbitCatalogDownload::Reporter,
                                           private BookOrbitSyncReporter {
 public:
  BookOrbitHomeRefreshActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, uint32_t payload = 0,
                               bool needsNetworkBoot = false)
      : Activity("BookOrbitHomeRefresh", renderer, mappedInput),
        payload(payload),
        needsNetworkBoot(needsNetworkBoot),
        syncBooks((payload & BOOKORBIT_HOME_REFRESH_PAYLOAD_SYNC_ALL) != 0) {}

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override { return state != State::Failed; }

 private:
  enum class State {
    Connecting,
    Scanning,
    Refreshing,
    DecodingCovers,
    ScanSummary,
    Failed,
    SyncBooks,
    ReviewPosition,
    OfferUpdate,
    UpdatingBook,
    BookSummary
  };

  // Runs the scan's offline half, then joins Wi-Fi.
  void connect();
  // Puts the step's message on screen before the blocking work it announces.
  void showStep(State step);
  void runRefresh();
  // Repaints the scan's step: at once when the step changes, then at most every few seconds.
  static void onScanProgress(void* context, BookOrbitDeviceScan::Step step, size_t done, size_t total);
  void setScanSummary(const BookOrbitDeviceScan::Summary& summary);

  void releaseForTransfer() override {}
  void reportProgress(size_t downloaded, size_t total, bool redraw) override;
  bool cancelRequested() override;
  const uint32_t payload;
  const bool needsNetworkBoot;
  size_t transferDone = 0;
  size_t transferTotal = 0;
  // The sync session takes a context-free stop callback.
  static BookOrbitHomeRefreshActivity* activeBatch;
  static bool batchCancelled();
  bool prepareDownloads();
  bool syncLibrary();  // false when waiting for a per-book decision
  bool recordBookResult(BookOrbitBookSync::Result result);
  void nextIssue();
  void continueAfterDecision(BookOrbitBookSync::Result result);
  void reviewPosition();
  void updateBook();
  BookOrbitBookSync::Result syncUpdatedCopy();
  BookOrbitBookSync::Result syncCurrentCopy(const BookOrbitSyncClient::Session& session);
  int64_t issueBookId = 0;
  int64_t issueFileId = 0;
  std::string issuePath;
  std::string issueHash;
  bool backRequested() const;
  bool wakeRequested() const override;
  // Keep the bar in books while showing the current operation underneath the title.
  const char* bookPhase = nullptr;  // Phase labels come from the pinned I18n strings.
  void setStatus(const char* status) override;
  void beginPhase(const char* status, size_t) override { setStatus(status); }
  void reportProgress(size_t, size_t) override {}
  void endPhase() override {}
  void onExit() override;

  const bool syncBooks;
  mutable bool cancelled = false;
  bool waitForBackRelease = false;
  uint32_t epochBeforeWifi = 0;
  unsigned long wifiSelectionAt = 0;
  FsFile downloads;
  size_t totalBooks = 0;
  size_t visited = 0;
  unsigned synced = 0;
  unsigned skipped = 0;
  unsigned failed = 0;
  StrId resultLabel = StrId::STR_COMPLETE;
  std::string currentTitle;
  // Titles needing attention are streamed to SD. The summary reads one at a time.
  FsFile issues;
  unsigned issueCount = 0;
  unsigned issueNumber = 0;
  StrId issueReason = StrId::STR_SYNC_FAILED_MSG;

  State state = State::Connecting;
  bool scanPending = false;
  bool refreshPending = false;
  unsigned long failedAt = 0;
  unsigned long summaryAt = 0;
  // The scan's step on screen, and when it was last painted.
  BookOrbitDeviceScan::Step scanStep = BookOrbitDeviceScan::Step::ReadingCard;
  size_t scanDone = 0;
  size_t scanTotal = 0;
  unsigned long scanPaintedAt = 0;
  // What the scan did, shown under the covers step and before the restart; empty when it
  // recognised nothing.
  std::string summaryLines[2];
};
