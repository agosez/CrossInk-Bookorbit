#pragma once

#include <string>

#include "BookOrbitCollections.h"
#include "activities/Activity.h"

/**
 * The BookOrbit collection sync's screen: joins Wi-Fi, runs BookOrbitCollections::run() while
 * naming the collection and the book under way, then holds what the run did for a moment and
 * restarts to where it was asked for. Back stops it, even while a request waits for the server.
 *
 * It runs in its own network boot (NetworkBootTarget::BOOKORBIT_COLLECTION_SYNC). A shortcut
 * replaces the activity stack with it before that restart (networkBoot false), so that an open
 * reader saves its session and closes its files first.
 *
 * With Sync Automatically it is also a step of the manual BookOrbit sync
 * (BookOrbitHomeRefreshActivity), on that sync's connection: see runInsideSync().
 */
class BookOrbitCollectionSyncActivity final : public Activity, private BookOrbitCollections::Reporter {
 public:
  BookOrbitCollectionSyncActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, bool networkBoot,
                                  bool returnToReader)
      : Activity("BookOrbitCollectionSync", renderer, mappedInput),
        networkBoot(networkBoot),
        returnToReader(returnToReader) {}

  // Wi-Fi is up and stays the caller's: the activity finishes instead of restarting, its result
  // cancelled when Back stopped it.
  void runInsideSync() { insideSync = true; }

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override { return state != State::Failed; }

 private:
  enum class State : uint8_t { Connecting, Syncing, Summary, Failed };

  void connect();
  void runSync();
  // Restarts to where the sync was asked for: Wi-Fi leaves the heap too fragmented to go on.
  // Inside another sync, hands back to it.
  void land();
  // Puts the step on screen before the blocking work it announces.
  void showStep(State step);

  // BookOrbitCollections::Reporter
  void collectionProgress(const char* source, size_t number, size_t total, BookOrbitCollections::Action action,
                          const char* title, BookOrbitCollections::BookPosition book) override;
  void releaseForTransfer() override {}
  void reportProgress(size_t downloaded, size_t total, bool redraw) override;
  bool cancelRequested() override;

  const bool networkBoot;
  const bool returnToReader;
  bool insideSync = false;
  State state = State::Connecting;
  bool startPending = false;
  bool syncPending = false;
  bool cancelled = false;
  unsigned long shownAt = 0;  // the summary or the failure
  // The collection and the book under way, copied: the report borrows them from the plan on
  // the card.
  BookOrbitCollections::Action action = BookOrbitCollections::Action::Checking;
  std::string heading;
  std::string detail;
  size_t sourceNumber = 0;
  unsigned long paintedAt = 0;
  size_t transferDone = 0;
  size_t transferTotal = 0;
  std::string summaryLines[2];
};
