#pragma once

#include <string>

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
 * Under the BookOrbit theme it then refreshes the Home snapshot and runs the card scan on the
 * same connection, the step it shares with the manual sync (BookOrbitHomeSync).
 */
class BookOrbitSleepSyncActivity final : public Activity, private BookOrbitSyncEngine::Host {
 public:
  BookOrbitSleepSyncActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const std::string& epubPath,
                             BookOrbitSyncEngine::LocalPosition local);

  // Ends in deep sleep, or in a wake restart. Waits for loop(): at boot onEnter() runs inside
  // setup(), whose frames would sit under the TLS session on the loop task's 8 KB stack.
  void loop() override;
  bool isReaderActivity() const override { return true; }
  bool allowPowerAsConfirmInReaderMode() const override { return true; }
  // No gesture may act on a device the user sees asleep.
  bool blocksGlobalInput() const override { return true; }

 private:
  BookOrbitSyncEngine engine;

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
