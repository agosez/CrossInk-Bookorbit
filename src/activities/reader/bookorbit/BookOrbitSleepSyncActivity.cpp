#include "BookOrbitSleepSyncActivity.h"

#include <Arduino.h>
#include <Logging.h>
#include <Memory.h>
#include <WiFi.h>

#include <memory>
#include <utility>

#include "BookOrbitDeviceScan.h"
#include "BookOrbitHomeStore.h"
#include "BookOrbitSyncSimHooks.h"
#include "CrossPointSettings.h"
#include "SdCardFontSystem.h"
#include "SilentRestart.h"
#include "components/UITheme.h"
#include "components/themes/bookorbit/BookOrbitHomeCovers.h"
#include "network/SavedWifiConnect.h"

BookOrbitSleepSyncActivity::BookOrbitSleepSyncActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                                       const std::string& epubPath,
                                                       BookOrbitSyncEngine::LocalPosition local)
    : Activity("BookOrbitSleepSync", renderer, mappedInput),
      engine(renderer, *this, epubPath, std::move(local), /*unattended=*/true) {}

bool BookOrbitSleepSyncActivity::wakeRequested() const { return sleepSyncWakeRequested(); }

void BookOrbitSleepSyncActivity::wake() {
  // Checked only between steps, where every file the sync touches is consistent: each
  // step is retried by the next sync, so the attempt can simply end here.
  LOG_INF("BookOrbit", "Sleep sync cancelled: the device was woken");
  wakeFromSleepSync();
}

void BookOrbitSleepSyncActivity::loop() {
  using Outcome = BookOrbitSyncEngine::Outcome;
  LOG_INF("BookOrbit", "Sleep sync starting (free=%u maxAlloc=%u)", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
  sdFontSystem.releaseLoadedFont(renderer);
  // The BookOrbit theme's sync also recognises books copied to the card. Its offline half
  // (the Library index, the hashes) runs before Wi-Fi takes its share of the heap.
  const bool bookOrbitHome = UITheme::hasBookOrbitHome();
  if (bookOrbitHome) BookOrbitDeviceScan::prepare(&sleepSyncWakeRequested);
  bool connected = false;
  Outcome outcome = Outcome::Postponed;
  if (SavedWifiConnect::connect(&sleepSyncWakeRequested)) {
    connected = true;
    LOG_DBG("BookOrbit", "WiFi connected, starting sync");
    WiFi.setSleep(false);
    sdFontSystem.releaseForNetwork(renderer);
    // The whole sync runs synchronously from here, decisions included.
    outcome = engine.run();
    if (outcome == Outcome::Woken) wake();
  } else if (wakeRequested()) {
    wake();
  } else {
    LOG_INF("BookOrbit", "Sleep sync skipped: no saved network answered");
  }
  engine.closeSession();
  // The BookOrbit Home draws from what this boot's network leaves behind. Each step is
  // retried by the next sync, so a wake press can end it anywhere. Its tile dates the
  // snapshot as the last sync: a sync that failed for the book leaves it as it was, or
  // the tile would report as done a sync whose progress never reached the server.
  const bool homeShown = connected && bookOrbitHome;
  const bool refreshHome = homeShown && outcome != Outcome::Failed;
  if (homeShown && !refreshHome) LOG_INF("BookOrbit", "Sleep sync failed: the Home snapshot stays as it was");
  // On the heap: the loop task's stack holds the TLS session.
  const std::unique_ptr<BookOrbitHomeStore::CoverPlan> homeCovers =
      refreshHome ? makeUniqueNoThrow<BookOrbitHomeStore::CoverPlan>() : nullptr;
  if (refreshHome && !homeCovers) LOG_ERR("BookOrbit", "Cannot allocate the Home plan: the snapshot waits");
  if (homeCovers) BookOrbitHomeCovers::forSync(renderer, SETTINGS.shouldTrackReadingStats(), *homeCovers);
  const bool refreshed =
      homeCovers && !sleepSyncWakeRequested() && BookOrbitHomeStore::refresh(&sleepSyncWakeRequested, *homeCovers);
  // As the manual sync does, a refresh that failed leaves the scan and the covers to the next
  // sync: the server or the connection is likely gone, and Home decodes what covers wait.
  if (refreshed && !sleepSyncWakeRequested()) BookOrbitDeviceScan::run(&sleepSyncWakeRequested);
  SavedWifiConnect::disconnect();
  if (refreshed && !sleepSyncWakeRequested()) {
    BookOrbitHomeStore::decodePendingCovers(&sleepSyncWakeRequested, *homeCovers);
  }
  LOG_INF("BookOrbit", "Sleep sync over (outcome=%d)", static_cast<int>(outcome));
  BookOrbitSyncSimHooks::endRunIfScripted("outcome", static_cast<int>(outcome));
  completeSleepAfterSleepSync();
}
