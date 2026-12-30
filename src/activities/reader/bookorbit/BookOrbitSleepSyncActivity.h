#pragma once

#include <optional>
#include <string>

#include "BookOrbitLibrarySync.h"
#include "BookOrbitSyncEngine.h"
#include "activities/Activity.h"

/**
 * The sync that runs behind the sleep screen (NetworkBootTarget::BOOKORBIT_SLEEP_SYNC).
 *
 * Nothing is drawn, so the sleep screen stays on the panel; the whole attempt runs inside the
 * first loop() and ends in deep sleep. With nobody there to answer the choice screen, progress
 * follows smart sync's rules and is left alone when they cannot decide (BookOrbitSyncEngine's
 * unattended mode). Power is the only input: the press that would wake the device cancels it.
 *
 * When Books to Sync is All Books, the other books with changes follow the open one
 * (BookOrbitLibrarySync), and the sync runs without an open book too. So do the collections
 * kept on the card with Sync Automatically (BookOrbitCollections). Under the BookOrbit theme it then refreshes the Home
 * snapshot and runs the card scan on the same connection, the step it shares with the manual sync (BookOrbitHomeSync).
 */
class BookOrbitSleepSyncActivity final : public Activity, private BookOrbitSyncEngine::Host {
 public:
  // epubPath empty: no open book to sync first. syncLibrary: the other books follow.
  // syncCollections: then the collections kept on the card.
  BookOrbitSleepSyncActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const std::string& epubPath,
                             BookOrbitSyncEngine::LocalPosition local, bool syncLibrary, bool syncCollections);

  // Ends in deep sleep, or in a wake restart. Waits for loop(): at boot onEnter() runs inside
  // setup(), whose frames would sit under the TLS session on the loop task's 8 KB stack.
  void loop() override;
  bool isReaderActivity() const override { return true; }
  bool allowPowerAsConfirmInReaderMode() const override { return true; }
  // No gesture may act on a device the user sees asleep.
  bool blocksGlobalInput() const override { return true; }

 private:
  std::optional<BookOrbitSyncEngine> engine;
  std::optional<BookOrbitLibrarySync> library;
  const bool syncCollections;

  // Abandons the sync for a wake press: the device reboots.
  static void wake();

  // BookOrbitSyncEngine::Host. Nothing is drawn, and the connection stays up for the Home,
  // which closes it.
  void beginPhase(const char*, size_t) override {}
  void reportProgress(size_t, size_t) override {}
  void endPhase() override {}
  bool wakeRequested() const override;
  void showStatus(const char*) override {}
  bool showStatusNow(const char*) override { return true; }
  bool showUploadNow() override { return true; }
  void showSummary(const char*, const char*, const char*) override {}
  void releaseNetwork() override {}
};
