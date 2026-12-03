#include "BookOrbitSyncActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>
#include <WiFi.h>

#include <string>
#include <utility>

#include "BookOrbitCredentialStore.h"
#include "BookOrbitDeviceScan.h"
#include "BookOrbitHomeStore.h"
#include "BookOrbitSyncLaunch.h"
#include "BookOrbitSyncScreens.h"
#include "BookOrbitSyncSimHooks.h"
#include "CrossPointSettings.h"
#include "CrossPointState.h"
#include "MappedInputManager.h"
#include "SdCardFontSystem.h"
#include "SilentRestart.h"
#include "activities/ActivityManager.h"
#include "activities/browser/bookorbit/BookOrbitCatalogLink.h"
#include "activities/browser/bookorbit/BookOrbitCatalogListCache.h"
#include "activities/network/WifiSelectionActivity.h"
#include "activities/reader/ReaderUtils.h"
#include "components/TouchActionButtons.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "components/themes/bookorbit/BookOrbitHomeCovers.h"
#include "fontIds.h"
#include "network/SavedWifiConnect.h"

// This file mirrors src/activities/reader/KOReaderSyncActivity.cpp, whose network steps
// live in BookOrbitSyncEngine; see that file's comments for the rationale behind the
// heap/TLS-related steps. Kept as a separate, independent activity (rather than
// parameterizing the KOReader one) so BookOrbit support cannot regress the existing generic
// KOReader sync path.

BookOrbitSyncActivity::BookOrbitSyncActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                             const std::string& epubPath, const int currentSpineIndex,
                                             const int currentPage, const int totalPagesInSpine,
                                             KOReaderPosition localKoPos, std::string localChapterName,
                                             const std::optional<uint16_t> currentParagraphIndex,
                                             const bool networkBoot, const uint8_t readerOrientation,
                                             const bool sleepSync)
    : Activity("BookOrbitSync", renderer, mappedInput),
      localChapterName(std::move(localChapterName)),
      currentParagraphIndex(currentParagraphIndex),
      networkBoot(networkBoot),
      readerOrientation(readerOrientation),
      sleepSync(sleepSync),
      engine(renderer, *this, epubPath, {currentSpineIndex, currentPage, totalPagesInSpine, std::move(localKoPos)},
             sleepSync) {}

bool BookOrbitSyncActivity::smartSyncEnabled() const {
  return BOOKORBIT_STORE.getSyncBehavior() == BookOrbitSyncBehavior::SMART;
}

void BookOrbitSyncActivity::markAutoReturn() { autoReturnAt = millis() + AUTO_RETURN_DELAY_MS; }

void BookOrbitSyncActivity::setStatus(const char* message) {
  {
    RenderLock lock(*this);
    statusMessage = message;
  }
  requestUpdate(true);
}

void BookOrbitSyncActivity::fail(const char* message) {
  {
    RenderLock lock(*this);
    state = SYNC_FAILED;
    statusMessage = message;
  }
  requestUpdate(true);
}

void BookOrbitSyncActivity::beginPhase(const char* status, const size_t total) {
  {
    RenderLock lock(*this);
    statusMessage = status;
    progressDone = 0;
    progressTotal = total;
  }
  requestUpdate(true);
}

void BookOrbitSyncActivity::reportProgress(const size_t done, const size_t total) {
  {
    RenderLock lock(*this);
    progressDone = done;
    progressTotal = total;
  }
  requestUpdate(true);
}

void BookOrbitSyncActivity::endPhase() {
  RenderLock lock(*this);
  progressDone = 0;
  progressTotal = 0;
}

bool BookOrbitSyncActivity::wakeRequested() const { return sleepSync && sleepSyncWakeRequested(); }

void BookOrbitSyncActivity::showStatus(const char* message) { setStatus(message); }

bool BookOrbitSyncActivity::showStatusNow(const char* message) {
  {
    RenderLock lock(*this);
    statusMessage = message;
  }
  return requestUpdateAndWait() == RequestUpdateResult::Rendered;
}

bool BookOrbitSyncActivity::showUploadNow() {
  {
    RenderLock lock(*this);
    state = UPLOADING;
    statusMessage = tr(STR_UPLOAD_PROGRESS);
  }
  return requestUpdateAndWait() == RequestUpdateResult::Rendered;
}

void BookOrbitSyncActivity::showSummary(const char* title, const char* line1, const char* line2) {
  // Held on screen for a moment: the progress decision replaces this view immediately after,
  // and a count that flashes past is no better than no count at all.
  {
    RenderLock lock(*this);
    statusMessage = title;
    summaryLines[0] = line1 != nullptr ? line1 : "";
    summaryLines[1] = line2 != nullptr ? line2 : "";
  }
  requestUpdateAndWait();
  if (!sleepSync) delay(1500);
  RenderLock lock(*this);
  summaryLines[0].clear();
  summaryLines[1].clear();
}

void BookOrbitSyncActivity::showOutcome(const Outcome outcome) {
  switch (outcome) {
    case Outcome::Failed:
      fail(engine.failure().c_str());
      return;
    case Outcome::NoRemoteProgress: {
      {
        RenderLock lock(*this);
        state = NO_REMOTE_PROGRESS;
      }
      requestUpdate(true);
      return;
    }
    case Outcome::NeedsChoice: {
      {
        RenderLock lock(*this);
        state = SHOWING_RESULT;
        selectedOption = engine.localIsAhead() ? 1 : 0;  // 1 = Upload local, 0 = Apply remote
      }
      requestUpdate(true);
      return;
    }
    case Outcome::AlreadySynced: {
      {
        RenderLock lock(*this);
        state = SYNC_COMPLETE;
      }
      markAutoReturn();
      requestUpdate(true);
      return;
    }
    case Outcome::Applied:
      returnToReader();
      return;
    case Outcome::Uploaded: {
      {
        RenderLock lock(*this);
        state = UPLOAD_COMPLETE;
      }
      // Inside the Home sync the screen moves on too: the Home refresh is still to come.
      if (smartSyncEnabled() || inHomeSync) markAutoReturn();
      requestUpdate(true);
      return;
    }
    case Outcome::Woken:
      wake();
      return;
    case Outcome::Postponed:
      return;
  }
}

void BookOrbitSyncActivity::returnToReader() {
  // The sleep sync has no reader to go back to: runSleepSync() closes the session and
  // puts the device back to sleep once the attempt unwinds. It never offers an update: the
  // next manual sync does.
  if (sleepSync) return;
  if (offerBookUpdate()) return;
  if (inHomeSync) {
    // The Home refresh follows unless the book failed (reported as cancelled, see
    // BookOrbitHomeRefreshActivity::runBookSync()); that activity also ends the simulator's
    // scripted runs.
    LOG_INF("BookOrbit", "Book sync over (state=%d)", static_cast<int>(state));
    ActivityResult result;
    result.isCancelled = state == SYNC_FAILED;
    setResult(std::move(result));
    engine.closeSession();
    finish();
    return;
  }
  // Every sync outcome funnels through here: the deterministic place a scripted run ends at.
  BookOrbitSyncSimHooks::endRunIfScripted("state", static_cast<int>(state));
  engine.closeSession();
  activityManager.goToReader(engine.bookPath());
}

void BookOrbitSyncActivity::releaseNetwork() {
  // The sleep sync closes the connection itself, once the Home is refreshed (runSleepSync()).
  if (!sleepSync && !inHomeSync) SavedWifiConnect::disconnect();
}

bool BookOrbitSyncActivity::offerBookUpdate() {
  if (updateOffered || !engine.documentIncompatible()) return false;
  updateOffered = true;
  engine.closeSession();  // nothing more goes over it; the update restarts into the catalog
  {
    RenderLock lock(*this);
    state = UPDATE_OFFER;
  }
  requestUpdate(true);
  return true;
}

void BookOrbitSyncActivity::startBookUpdate() {
  const std::string& epubPath = engine.bookPath();
  BookOrbitCatalogLink link;
  link.bookId = engine.updateBookId();
  link.replacePath = epubPath;
  // Shown on the download screen; the file name is what this device calls the book.
  link.title = epubPath.substr(epubPath.find_last_of('/') + 1);
  const size_t dot = link.title.rfind('.');
  if (dot != std::string::npos) link.title.resize(dot);
  // Through the catalog's network boot rather than a pushed catalog: leaving this activity in
  // place would run onExit()'s restart into the reader. The catalog reads the link back,
  // downloads over this file and reopens it.
  if (!BookOrbitCatalogListCache::saveEntryLink(link)) {
    LOG_ERR("BookOrbit", "Could not save the catalog link to update this copy");
    returnToReader();
    return;
  }
  LOG_INF("BookOrbit", "Restarting into the catalog to update %s (book %lld)", epubPath.c_str(),
          static_cast<long long>(link.bookId));
  SavedWifiConnect::disconnect();
  silentRestartToNetwork(NetworkBootTarget::BOOKORBIT_CATALOG);
  // Only returns when deep sleep is already under way, which ends this session anyway.
  BookOrbitCatalogListCache::discardEntryLink();
}

void BookOrbitSyncActivity::handleUpdateOfferInput(const bool backRequested) {
  const bool canUpdate = engine.updateBookId() != 0;
  if (BookOrbitSyncSimHooks::updateScripted() && canUpdate) {
    startBookUpdate();
    return;
  }
  if (BookOrbitSyncSimHooks::runScripted()) {
    returnToReader();
    return;
  }
  if (canUpdate && mappedInput.hasTouch()) {
    const Rect screen = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
    int touchedOption = -1;
    const auto touch =
        BookOrbitSyncScreens::promptTouch(mappedInput, screen, UITheme::getInstance().getMetrics(), touchedOption);
    if (touch == MappedInputManager::RowTouch::Down) return;
    if (touch == MappedInputManager::RowTouch::Tap) {
      if (touchedOption == 0) {
        startBookUpdate();
      } else if (touchedOption == 1) {
        returnToReader();
      }
      return;
    }
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    if (canUpdate) {
      startBookUpdate();
    } else {
      returnToReader();
    }
    return;
  }
  if (backRequested) returnToReader();
}

void BookOrbitSyncActivity::runSleepSync() {
  LOG_INF("BookOrbit", "Sleep sync starting (free=%u maxAlloc=%u)", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
  sdFontSystem.releaseLoadedFont(renderer);
  // The BookOrbit theme's sync also recognises books copied to the card. Its offline half
  // (the Library index, the hashes) runs before Wi-Fi takes its share of the heap.
  const bool bookOrbitHome = UITheme::hasBookOrbitHome();
  if (bookOrbitHome) BookOrbitDeviceScan::prepare(&sleepSyncWakeRequested);
  wifiActivated = true;
  bool wifiConnectedForSleepSync = false;
  if (SavedWifiConnect::connect(&sleepSyncWakeRequested)) {
    wifiConnectedForSleepSync = true;
    // The whole sync runs synchronously from here, decisions included.
    onWifiSelectionComplete(true);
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
  const bool homeShown = wifiConnectedForSleepSync && bookOrbitHome;
  const bool refreshHome = homeShown && state != SYNC_FAILED;
  if (homeShown && !refreshHome) LOG_INF("BookOrbit", "Sleep sync failed: the Home snapshot stays as it was");
  // On the heap: the loop task's stack holds the TLS session.
  const std::unique_ptr<BookOrbitHomeStore::CoverPlan> homeCovers =
      refreshHome ? makeUniqueNoThrow<BookOrbitHomeStore::CoverPlan>() : nullptr;
  if (refreshHome && !homeCovers) LOG_ERR("BookOrbit", "Cannot allocate the Home plan: the snapshot waits");
  const bool planned = homeCovers != nullptr;
  if (planned) BookOrbitHomeCovers::forSync(renderer, SETTINGS.shouldTrackReadingStats(), *homeCovers);
  if (planned && !sleepSyncWakeRequested()) BookOrbitHomeStore::refresh(&sleepSyncWakeRequested, *homeCovers);
  if (refreshHome && !sleepSyncWakeRequested()) BookOrbitDeviceScan::run(&sleepSyncWakeRequested);
  SavedWifiConnect::disconnect();
  if (planned && !sleepSyncWakeRequested()) {
    BookOrbitHomeStore::decodePendingCovers(&sleepSyncWakeRequested, *homeCovers);
  }
  LOG_INF("BookOrbit", "Sleep sync over (state=%d)", static_cast<int>(state));
  BookOrbitSyncSimHooks::endRunIfScripted("state", static_cast<int>(state));
  completeSleepAfterSleepSync();
}

void BookOrbitSyncActivity::wake() {
  // Checked only between steps, where every file the sync touches is consistent: each
  // step is retried by the next sync, so the attempt can simply end here.
  LOG_INF("BookOrbit", "Sleep sync cancelled: the device was woken");
  wakeFromSleepSync();
}

bool BookOrbitSyncActivity::consumeInitialConfirmRelease() {
  if (!lockInitialConfirmRelease) {
    return false;
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm) ||
      !mappedInput.isPressed(MappedInputManager::Button::Confirm)) {
    lockInitialConfirmRelease = false;
  }
  return true;
}

void BookOrbitSyncActivity::onWifiSelectionComplete(const bool success) {
  if (!success) {
    LOG_DBG("BookOrbit", "WiFi connection failed, exiting");
    returnToReader();
    return;
  }

  LOG_DBG("BookOrbit", "WiFi connected, starting sync");
  WiFi.setSleep(false);
  sdFontSystem.releaseForNetwork(renderer);

  {
    RenderLock lock(*this);
    state = SYNCING;
    statusMessage = tr(STR_SYNCING_TIME);
  }
  requestUpdate(true);

  showOutcome(engine.run());
}

uint8_t BookOrbitSyncActivity::screenOrientation(bool& fromReader) const {
  fromReader = readerOrientation < CrossPointSettings::ORIENTATION_COUNT;
  uint8_t orientation = fromReader ? readerOrientation : SETTINGS.orientation;
  const PendingOverlayResume& resume = APP_STATE.pendingOverlayResume;
  if (resume.origin == PendingOverlayOrigin::Reader && resume.overlay == PendingOverlayType::FrontlightDrawer &&
      resume.preserveReaderOrientation && resume.readerOrientation < CrossPointSettings::ORIENTATION_COUNT) {
    orientation = resume.readerOrientation;
    fromReader = true;
  }
  return orientation;
}

uint8_t BookOrbitSyncActivity::screenOrientation() const {
  bool fromReader = false;
  return screenOrientation(fromReader);
}

void BookOrbitSyncActivity::onEnter() {
  Activity::onEnter();
  LOG_INF("BookOrbit", "BookOrbit sync starting");

  // Already in its network boot, with no screen to orient or touch to route. The attempt
  // waits for loop(): at boot this onEnter() runs inside setup(), whose frames would sit
  // under the TLS session on the loop task's 8 KB stack.
  if (sleepSync) return;

  // Sync is a reader-originated activity, but its decision prompts are not
  // reader content. Keep their touch actions available even when the reader's
  // tap controls are disabled. (Mirrors KOReaderSyncActivity.)
  if (mappedInput.hasTouchHardware()) {
    mappedInput.setReaderTouchscreenOverride(true);
    touchOverrideActive = true;
  }

  bool hasReaderOrientation = false;
  const uint8_t syncOrientation = screenOrientation(hasReaderOrientation);
  ReaderUtils::applyOrientation(renderer, syncOrientation);
  lockInitialConfirmRelease = mappedInput.isPressed(MappedInputManager::Button::Confirm);

  if (!BOOKORBIT_STORE.hasCredentials()) {
    state = NO_CREDENTIALS;
    requestUpdate();
    return;
  }

  // Restart into a minimal network boot first exactly like the KOReader sync flow.
  // By the time onEnter() runs, the reader has already exited cleanly:
  // progress is saved and the reading-session stats are queued, so nothing is lost to the restart.
  // The paragraph anchor is the one piece of the position that lives only in RAM
  if (!networkBoot) {
    silentRestartToNetwork(
        NetworkBootTarget::BOOKORBIT_SYNC,
        BookOrbitSyncLaunch::restartPayload(currentParagraphIndex, syncOrientation, hasReaderOrientation));
    return;  // only reached when a deep sleep in progress suppressed the restart
  }

  if (inHomeSync) {
    // Wi-Fi belongs to the Home sync, which already joined it. From onEnter() a step's
    // render would only be drawn once the whole sync was over.
    startPending = true;
    return;
  }

  sdFontSystem.releaseLoadedFont(renderer);
  wifiActivated = true;

  if (WiFi.status() == WL_CONNECTED) {
    LOG_DBG("BookOrbit", "Already connected to WiFi");
    onWifiSelectionComplete(true);
    return;
  }

  LOG_DBG("BookOrbit", "Launching WifiSelectionActivity...");
  startActivityForResult(std::make_unique<WifiSelectionActivity>(renderer, mappedInput),
                         [this](const ActivityResult& result) { onWifiSelectionComplete(!result.isCancelled); });
}

void BookOrbitSyncActivity::onExit() {
  if (touchOverrideActive) {
    mappedInput.setReaderTouchscreenOverride(false);
    touchOverrideActive = false;
  }
  Activity::onExit();

  engine.closeSession();
  if (wifiActivated) {
    SavedWifiConnect::disconnect();
    silentRestartToReader();
  }
}

Rect BookOrbitSyncActivity::headerBandRect() const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect screen = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  // Touch devices get the compact band the back button is drawn into, which is
  // not metrics.headerHeight: content below it starts lower.
  return Rect{screen.x, screen.y + metrics.topPadding, screen.width,
              TouchHeaderBackButton::height(metrics, mappedInput)};
}

void BookOrbitSyncActivity::drawHints(const char* confirm, const char* up, const char* down) {
  const auto labels = mappedInput.mapLabels(tr(STR_BACK), confirm, up, down);
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4, true);
}

void BookOrbitSyncActivity::render(RenderLock&&) {
  // The sleep screen stays on the panel for the whole sleep sync.
  if (sleepSync) return;

  renderer.clearScreen();

  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect screen = UITheme::getInstance().getScreenSafeArea(renderer, true, false);

  // On touch devices the title band carries the way back: the result screen's
  // choices are the only other tap targets, and the rest have none at all.
  const Rect header = headerBandRect();
  if (mappedInput.hasTouchHardware()) {
    TouchHeaderBackButton::draw(renderer, header, tr(STR_BOOKORBIT_SYNC), /*readerContext=*/true);
  } else {
    GUI.drawHeader(renderer, header, tr(STR_BOOKORBIT_SYNC));
  }

  const int top = screen.y + screen.height / 2 - 40;
  switch (state) {
    case NO_CREDENTIALS:
      UITheme::drawCenteredText(renderer, screen, UI_10_FONT_ID, top, tr(STR_NO_CREDENTIALS_MSG), true,
                                EpdFontFamily::BOLD);
      UITheme::drawCenteredText(renderer, screen, UI_10_FONT_ID, top + 40, tr(STR_BOOKORBIT_SETUP_HINT), true,
                                EpdFontFamily::BOLD);
      drawHints();
      break;
    case SYNCING:
    case UPLOADING:
      BookOrbitSyncScreens::drawStatus(renderer, screen, metrics, top, statusMessage.c_str(), summaryLines,
                                       progressDone, progressTotal);
      break;
    case SHOWING_RESULT:
      renderResult(screen, metrics, header.y + header.height + metrics.verticalSpacing);
      break;
    case NO_REMOTE_PROGRESS:
      UITheme::drawCenteredText(renderer, screen, UI_10_FONT_ID, top, tr(STR_NO_REMOTE_MSG), true, EpdFontFamily::BOLD);
      UITheme::drawCenteredText(renderer, screen, UI_10_FONT_ID, top + 40, tr(STR_UPLOAD_PROMPT));
      if (mappedInput.hasTouch()) {
        const auto actions = BookOrbitSyncScreens::noRemoteProgressActionLayout(screen, metrics);
        const char* actionLabels[] = {tr(STR_UPLOAD), tr(STR_CANCEL)};
        TouchActionButtons::draw(renderer, actions, actionLabels, 0, -1, UI_10_FONT_ID);
      }
      drawHints(tr(STR_UPLOAD));
      break;
    case SYNC_COMPLETE:
      UITheme::drawCenteredText(renderer, screen, UI_10_FONT_ID, top, tr(STR_ALREADY_SYNCED), true,
                                EpdFontFamily::BOLD);
      drawHints();
      break;
    case UPLOAD_COMPLETE:
      UITheme::drawCenteredText(renderer, screen, UI_10_FONT_ID, top, tr(STR_UPLOAD_SUCCESS), true,
                                EpdFontFamily::BOLD);
      drawHints();
      break;
    case SYNC_FAILED:
      BookOrbitSyncScreens::drawFailure(renderer, screen, metrics, top, statusMessage.c_str());
      drawHints();
      break;
    case UPDATE_OFFER: {
      const bool canUpdate = engine.updateBookId() != 0;
      BookOrbitSyncScreens::drawUpdateOffer(renderer, screen, metrics, top, canUpdate && mappedInput.hasTouch());
      const auto labels =
          mappedInput.mapLabels(canUpdate ? tr(STR_NOT_NOW) : tr(STR_BACK), canUpdate ? tr(STR_UPDATE) : "", "", "");
      GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4, true);
      break;
    }
    case WIFI_SELECTION:
    case CONNECTING:
      // Nothing of this activity's own is shown before the sync starts.
      return;
  }
  renderer.displayBuffer();
}

void BookOrbitSyncActivity::renderResult(const Rect& screen, const ThemeMetrics& metrics, const int top) {
  const BookOrbitSyncEngine::LocalPosition& local = engine.local();
  const CrossPointPosition& remotePosition = engine.remotePosition();
  const std::optional<std::string> remoteTitle = engine.remoteChapterTitle();
  const std::string remoteChapter =
      remoteTitle ? *remoteTitle
                  : (std::string(tr(STR_SECTION_PREFIX)) + std::to_string(remotePosition.spineIndex + 1));
  const std::string localChapter = !localChapterName.empty()
                                       ? localChapterName
                                       : (std::string(tr(STR_SECTION_PREFIX)) + std::to_string(local.spineIndex + 1));

  char remotePageStr[48];
  snprintf(remotePageStr, sizeof(remotePageStr), tr(STR_SYNC_PAGE_FORMAT), remotePosition.pageNumber + 1);
  char localPageStr[48];
  snprintf(localPageStr, sizeof(localPageStr), tr(STR_SYNC_PAGE_TOTAL_FORMAT), local.pageNumber + 1,
           local.totalPagesInSpine);

  // remoteLocalPercent, not the server's raw percentage: the raw value comes from the
  // sender's engine and is not comparable with the local card drawn beside it.
  const BookOrbitSyncScreens::ProgressCard remoteCard{tr(STR_SYNC_REMOTE_TITLE), engine.remoteDevice().c_str(),
                                                      remotePageStr, remoteChapter.c_str(), engine.remotePercent()};
  const BookOrbitSyncScreens::ProgressCard localCard{tr(STR_STATS_THIS_DEVICE_SCREEN), nullptr, localPageStr,
                                                     localChapter.c_str(), local.progress.percentage};
  BookOrbitSyncScreens::drawResult(renderer, screen, metrics, top, remoteCard, localCard, selectedOption,
                                   mappedInput.hasTouchHardware());
  drawHints(tr(STR_SELECT), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
}

void BookOrbitSyncActivity::loop() {
  if (sleepSync) {
    runSleepSync();  // ends in deep sleep or in a wake restart
    return;
  }

  if (startPending) {
    startPending = false;
    onWifiSelectionComplete(true);
    return;
  }

  if (consumeInitialConfirmRelease()) {
    return;
  }

  // The title band's back button, on the devices that have touch.
  const bool backRequested = mappedInput.wasReleased(MappedInputManager::Button::Back) ||
                             TouchHeaderBackButton::wasTapped(mappedInput, headerBandRect());

  if (state == NO_CREDENTIALS || state == SYNC_FAILED || state == UPLOAD_COMPLETE || state == SYNC_COMPLETE) {
    // Armed only by the smart outcomes: the screen already said everything it
    // has to say, so it walks back to the book on its own.
    if (autoReturnAt != 0 && millis() >= autoReturnAt) {
      returnToReader();
      return;
    }
    if (backRequested) {
      returnToReader();
    }
    return;
  }

  if (state == SHOWING_RESULT) {
    handleResultInput(backRequested);
    return;
  }

  if (state == UPDATE_OFFER) {
    handleUpdateOfferInput(backRequested);
    return;
  }

  if (state == NO_REMOTE_PROGRESS) {
    handleNoRemoteProgressInput(backRequested);
  }
}

void BookOrbitSyncActivity::handleResultInput(const bool backRequested) {
  switch (BookOrbitSyncSimHooks::scriptedChoice()) {
    case BookOrbitSyncSimHooks::Choice::Upload:
      showOutcome(engine.uploadLocal());
      return;
    case BookOrbitSyncSimHooks::Choice::Apply:
      showOutcome(engine.applyRemote());
      return;
    case BookOrbitSyncSimHooks::Choice::None:
      break;
  }
  // Touch: pressing a button highlights it, releasing on it takes the choice.
  // The same layout the draw used, so a translated label cannot move one
  // without the other.
  if (mappedInput.hasTouchHardware()) {
    const auto& metrics = UITheme::getInstance().getMetrics();
    const Rect screen = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
    const auto actions = BookOrbitSyncScreens::resultActionLayout(screen, metrics, true);
    const Rect& first = actions.buttons[0];
    int touchedOption = -1;
    const auto touch = mappedInput.rowTouch(touchedOption, first.y, actions.buttons[1].y - first.y, actions.count,
                                            first.x, first.x + first.width, first.height);
    if (touch == MappedInputManager::RowTouch::Down) {
      if (selectedOption != touchedOption) {
        selectedOption = touchedOption;
        requestUpdate();
      }
      return;
    }
    if (touch == MappedInputManager::RowTouch::Tap) {
      selectedOption = touchedOption;
      if (selectedOption == 0) {
        showOutcome(engine.applyRemote());
      } else {
        showOutcome(engine.uploadLocal());
      }
      return;
    }
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Up) ||
      mappedInput.wasReleased(MappedInputManager::Button::Left)) {
    selectedOption = (selectedOption + 1) % 2;
    requestUpdate();
  } else if (mappedInput.wasReleased(MappedInputManager::Button::Down) ||
             mappedInput.wasReleased(MappedInputManager::Button::Right)) {
    selectedOption = (selectedOption + 1) % 2;
    requestUpdate();
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    if (selectedOption == 0) {
      showOutcome(engine.applyRemote());
    } else if (selectedOption == 1) {
      showOutcome(engine.uploadLocal());
    }
  }

  if (backRequested) {
    returnToReader();
  }
}

void BookOrbitSyncActivity::handleNoRemoteProgressInput(const bool backRequested) {
  // Uploading is the prompt's only affirmative action, whatever the scripted choice.
  if (BookOrbitSyncSimHooks::scriptedChoice() != BookOrbitSyncSimHooks::Choice::None) {
    showOutcome(engine.uploadLocal());
    return;
  }
  if (mappedInput.hasTouch()) {
    const Rect screen = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
    int touchedOption = -1;
    const auto touch =
        BookOrbitSyncScreens::promptTouch(mappedInput, screen, UITheme::getInstance().getMetrics(), touchedOption);
    if (touch == MappedInputManager::RowTouch::Down) return;
    if (touch == MappedInputManager::RowTouch::Tap) {
      if (touchedOption == 0) {
        showOutcome(engine.uploadLocal());
      } else if (touchedOption == 1) {
        returnToReader();
      }
      return;
    }
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    showOutcome(engine.uploadLocal());
  }

  if (backRequested) {
    returnToReader();
  }
}
