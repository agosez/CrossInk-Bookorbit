#pragma once

#include <memory>
#include <string>

#include "BookOrbitDeviceScan.h"
#include "activities/Activity.h"

class BookOrbitLibrarySync;
class BookOrbitSyncActivity;

/**
 * The manual sync that does more than the open book: the BookOrbit theme's, the one its Home
 * tile and BookOrbit Sync start, and BookOrbit Sync's under any theme when Books to Sync is All
 * Books. The same steps as the sleep sync: it connects, syncs the open book when there is one
 * (as a child, BookOrbitSyncActivity, with its screens and choices), then the other books
 * with changes (BookOrbitLibrarySync) when the setting says so, then, under the BookOrbit
 * theme, replaces the BookOrbit Home snapshot on the same connection. It restarts to Home or
 * to the book. Runs in its own network boot (NetworkBootTarget::BOOKORBIT_HOME_REFRESH from
 * Home, BOOKORBIT_SYNC from a shortcut), which also lets it decode the fetched covers from a
 * heap Wi-Fi has just given back.
 *
 * Under the BookOrbit theme it also runs the card scan (BookOrbitDeviceScan), which can take
 * minutes on a card full of new books: the screen names each step with its count, and ends
 * on what the scan did.
 */
class BookOrbitHomeRefreshActivity final : public Activity {
 public:
  // Where the device goes once the sync is over.
  enum class Landing : uint8_t { Home, Reader };

  // bookSync: the open book's sync, run first; null refreshes the Home alone. syncLibrary: the
  // other books follow it.
  BookOrbitHomeRefreshActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                               std::unique_ptr<BookOrbitSyncActivity> bookSync = nullptr,
                               Landing landing = Landing::Home, bool syncLibrary = false);
  ~BookOrbitHomeRefreshActivity() override;

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override { return state != State::Failed; }

 private:
  enum class State {
    Connecting,
    Scanning,
    SyncingBooks,
    BooksSummary,
    Refreshing,
    DecodingCovers,
    ScanSummary,
    Failed
  };

  // Runs the scan's and the other books' offline half, then joins Wi-Fi.
  void connect();
  // Puts the step's message on screen before the blocking work it announces.
  void showStep(State step);
  void runBookSync();
  void runLibrary();
  // The steps after the open book's, and after the other books'.
  void afterBook();
  void afterLibrary();
  void runRefresh();
  // Restarts to where the sync was started for.
  void land();
  // Repaints the scan's step: at once when the step changes, then at most every few seconds.
  static void onScanProgress(void* context, BookOrbitDeviceScan::Step step, size_t done, size_t total);
  static void onLibraryBook(void* context, size_t done, size_t total);
  void setScanSummary(const BookOrbitDeviceScan::Summary& summary);

  std::unique_ptr<BookOrbitSyncActivity> bookSync;
  Landing landing;
  // Under the BookOrbit theme: the Home's refresh and the card scan.
  const bool withHome;
  std::unique_ptr<BookOrbitLibrarySync> library;
  bool bookSyncRan = false;
  bool libraryRan = false;

  State state = State::Connecting;
  bool scanPending = false;
  bool bookSyncPending = false;
  bool libraryPending = false;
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
  // The other books' sync: the book under way, then what it did.
  size_t booksDone = 0;
  size_t booksTotal = 0;
  std::string bookLines[2];
};
