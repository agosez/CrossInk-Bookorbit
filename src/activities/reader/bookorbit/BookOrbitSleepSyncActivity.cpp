#include "BookOrbitSleepSyncActivity.h"

#include <Arduino.h>
#include <BookOrbitServer.h>
#include <Logging.h>
#include <WiFi.h>

#include <utility>

#include "BookOrbitCollections.h"
#include "BookOrbitCredentialStore.h"
#include "BookOrbitDeviceScan.h"
#include "BookOrbitHomeSync.h"
#include "BookOrbitSyncSimHooks.h"
#include "SdCardFontSystem.h"
#include "SilentRestart.h"
#include "activities/browser/bookorbit/BookOrbitCatalogDownload.h"
#include "components/UITheme.h"
#include "network/SavedWifiConnect.h"

namespace {
// A download behind the sleep screen: nothing drawn, and the wake press cancels it.
class QuietDownload final : public BookOrbitCollections::Reporter {
 public:
  void collectionProgress(const char*, size_t, size_t, BookOrbitCollections::Action, const char*,
                          BookOrbitCollections::BookPosition) override {}
  void releaseForTransfer() override {}
  void reportProgress(size_t, size_t, bool) override {}
  bool cancelRequested() override { return sleepSyncWakeRequested(); }
};
}  // namespace

BookOrbitSleepSyncActivity::BookOrbitSleepSyncActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                                       const std::string& epubPath,
                                                       BookOrbitSyncEngine::LocalPosition local, const bool syncLibrary,
                                                       const bool syncCollections)
    : Activity("BookOrbitSleepSync", renderer, mappedInput), syncCollections(syncCollections) {
  BookOrbitSyncEngine::Host& host = *this;  // a private base, out of reach of emplace()
  if (!epubPath.empty()) engine.emplace(renderer, host, epubPath, std::move(local), /*unattended=*/true);
  if (syncLibrary) library.emplace(renderer, &sleepSyncWakeRequested, BookOrbitLibrarySync::Progress{});
}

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
  // The wake press also ends a request that waits for the server.
  const BookOrbitServer::Operation operation([](void*) { return sleepSyncWakeRequested(); }, nullptr);
  sdFontSystem.releaseLoadedFont(renderer);
  // The BookOrbit theme's sync also recognises books copied to the card. Its offline half
  // (the Library index, the hashes) runs before Wi-Fi takes its share of the heap.
  const bool bookOrbitHome = UITheme::hasBookOrbitHome();
  if (bookOrbitHome) BookOrbitDeviceScan::prepare(&sleepSyncWakeRequested);
  if (library) library->prepare(engine ? engine->bookPath() : std::string());
  bool connected = false;
  // Without an open book, nothing failed that the Home's refresh should wait for.
  Outcome outcome = Outcome::Postponed;
  if (SavedWifiConnect::connect(&sleepSyncWakeRequested)) {
    connected = true;
    LOG_DBG("BookOrbit", "WiFi connected, starting sync");
    WiFi.setSleep(false);
    sdFontSystem.releaseForNetwork(renderer);
    // The whole sync runs synchronously from here, decisions included.
    BookOrbitSyncEngine::setClock();
    if (wakeRequested()) wake();
    if (engine) {
      outcome = engine->run();
      if (outcome == Outcome::Woken) wake();
      engine->closeSession();
    }
    // A book that failed most likely failed for the server or the network: the others wait too.
    if (library && outcome != Outcome::Failed) {
      if (!library->ask()) wake();
      // Nobody can be asked here: the books read elsewhere come only when the setting says so.
      if (BOOKORBIT_STORE.getDownloadReadElsewhere()) {
        QuietDownload reporter;
        for (size_t i = 0; i < library->offers().size(); i++) {
          if (library->download(i, reporter) == BookOrbitLibrarySync::DownloadResult::Cancelled) wake();
        }
      }
      if (!library->run()) wake();
    }
    if (syncCollections && outcome != Outcome::Failed) {
      // Done with them: the downloads and their TLS session get their heap.
      engine.reset();
      library.reset();
      QuietDownload reporter;
      const BookOrbitCollections::Summary summary = BookOrbitCollections::run(reporter);
      LOG_INF("Collections", "%u downloaded, %u removed, %u deferred (result=%d, free=%u maxAlloc=%u)",
              summary.downloaded, summary.removed, summary.deferred, static_cast<int>(summary.result),
              ESP.getFreeHeap(), ESP.getMaxAllocHeap());
      if (summary.result == BookOrbitCollections::Result::Cancelled || wakeRequested()) wake();
    }
  } else if (wakeRequested()) {
    wake();
  } else {
    LOG_INF("BookOrbit", "Sleep sync skipped: no saved network answered");
  }
  if (engine) engine->closeSession();
  // The BookOrbit Home draws from what this boot's network leaves behind. Each step is
  // retried by the next sync, so a wake press can end it anywhere. Its tile dates the
  // snapshot as the last sync: a sync that failed for the book leaves it as it was, or
  // the tile would report as done a sync whose progress never reached the server. A book the
  // server's library lacks is no failure (Outcome::NotInLibrary): no sync will ever take it.
  const bool homeShown = connected && bookOrbitHome;
  const bool refreshHome = homeShown && outcome != Outcome::Failed;
  if (homeShown && !refreshHome) LOG_INF("BookOrbit", "Sleep sync failed: the Home snapshot stays as it was");
  BookOrbitHomeSync home(renderer, &sleepSyncWakeRequested);
  if (refreshHome) home.refreshAndScan();
  SavedWifiConnect::disconnect();
  home.markFinishedBooks();
  home.decodeCovers();
  LOG_INF("BookOrbit", "Sleep sync over (outcome=%d)", static_cast<int>(outcome));
  BookOrbitSyncSimHooks::endRunIfScripted("outcome", static_cast<int>(outcome));
  completeSleepAfterSleepSync();
}
