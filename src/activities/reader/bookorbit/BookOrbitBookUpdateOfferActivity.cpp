#include "BookOrbitBookUpdateOfferActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>

#include <utility>

#include "BookOrbitSyncScreens.h"
#include "BookOrbitSyncSimHooks.h"
#include "MappedInputManager.h"
#include "SilentRestart.h"
#include "activities/browser/bookorbit/BookOrbitCatalogLink.h"
#include "activities/browser/bookorbit/BookOrbitCatalogListCache.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "network/SavedWifiConnect.h"

BookOrbitBookUpdateOfferActivity::BookOrbitBookUpdateOfferActivity(GfxRenderer& renderer,
                                                                   MappedInputManager& mappedInput,
                                                                   std::string epubPath, const int64_t bookId)
    : Activity("BookOrbitBookUpdateOffer", renderer, mappedInput), epubPath(std::move(epubPath)), bookId(bookId) {}

void BookOrbitBookUpdateOfferActivity::onEnter() {
  Activity::onEnter();
  requestUpdate(true);
}

Rect BookOrbitBookUpdateOfferActivity::headerBandRect() const {
  return BookOrbitSyncScreens::headerBand(UITheme::getInstance().getScreenSafeArea(renderer, true, false),
                                          UITheme::getInstance().getMetrics(), mappedInput);
}

void BookOrbitBookUpdateOfferActivity::startUpdate() {
  BookOrbitCatalogLink link;
  link.bookId = bookId;
  link.replacePath = epubPath;
  // Shown on the download screen; the file name is what this device calls the book.
  link.title = epubPath.substr(epubPath.find_last_of('/') + 1);
  const size_t dot = link.title.rfind('.');
  if (dot != std::string::npos) link.title.resize(dot);
  // Through the catalog's network boot rather than a pushed catalog: leaving the sync in place
  // would run its onExit()'s restart into the reader. The catalog reads the link back,
  // downloads over this file and reopens it.
  if (!BookOrbitCatalogListCache::saveEntryLink(link)) {
    LOG_ERR("BookOrbit", "Could not save the catalog link to update this copy");
    finish();
    return;
  }
  LOG_INF("BookOrbit", "Restarting into the catalog to update %s (book %lld)", epubPath.c_str(),
          static_cast<long long>(link.bookId));
  SavedWifiConnect::disconnect();
  silentRestartToNetwork(NetworkBootTarget::BOOKORBIT_CATALOG);
  // Only returns when deep sleep is already under way, which ends this session anyway.
  BookOrbitCatalogListCache::discardEntryLink();
}

void BookOrbitBookUpdateOfferActivity::loop() {
  // The title band's back button, on the devices that have touch.
  const bool backRequested = mappedInput.wasReleased(MappedInputManager::Button::Back) ||
                             TouchHeaderBackButton::wasTapped(mappedInput, headerBandRect());
  if (BookOrbitSyncSimHooks::updateScripted() && canUpdate()) {
    startUpdate();
    return;
  }
  if (BookOrbitSyncSimHooks::runScripted()) {
    finish();
    return;
  }
  if (canUpdate() && mappedInput.hasTouch()) {
    const Rect screen = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
    int touchedOption = -1;
    const auto touch =
        BookOrbitSyncScreens::promptTouch(mappedInput, screen, UITheme::getInstance().getMetrics(), touchedOption);
    if (touch == MappedInputManager::RowTouch::Down) return;
    if (touch == MappedInputManager::RowTouch::Tap) {
      if (touchedOption == 0) {
        startUpdate();
      } else if (touchedOption == 1) {
        finish();
      }
      return;
    }
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    if (canUpdate()) {
      startUpdate();
    } else {
      finish();
    }
    return;
  }
  if (backRequested) finish();
}

void BookOrbitBookUpdateOfferActivity::render(RenderLock&&) {
  renderer.clearScreen();
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect screen = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  BookOrbitSyncScreens::drawHeader(renderer, headerBandRect(), mappedInput.hasTouchHardware());
  const int top = screen.y + screen.height / 2 - 40;
  BookOrbitSyncScreens::drawUpdateOffer(renderer, screen, metrics, top, canUpdate() && mappedInput.hasTouch());
  const auto labels =
      mappedInput.mapLabels(canUpdate() ? tr(STR_NOT_NOW) : tr(STR_BACK), canUpdate() ? tr(STR_UPDATE) : "", "", "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4, true);
  renderer.displayBuffer();
}
