#include "BookOrbitHomeSync.h"

#include <Logging.h>
#include <Memory.h>

#include "CrossPointSettings.h"
#include "components/themes/bookorbit/BookOrbitHomeCovers.h"

BookOrbitHomeSync::BookOrbitHomeSync(GfxRenderer& renderer, const BookOrbitHomeStore::StopCheck cancelled)
    : renderer(renderer), cancelled(cancelled) {}

bool BookOrbitHomeSync::refreshAndScan(const BookOrbitDeviceScan::Progress* scanProgress) {
  plan = makeUniqueNoThrow<BookOrbitHomeStore::CoverPlan>();
  if (!plan) {
    LOG_ERR("BookOrbit", "Cannot allocate the Home plan: the snapshot waits");
    return false;
  }
  BookOrbitHomeCovers::forSync(renderer, SETTINGS.shouldTrackReadingStats(), *plan);
  refreshed = !stopped() && BookOrbitHomeStore::refresh(cancelled, *plan);
  if (refreshed && !stopped()) scan = BookOrbitDeviceScan::run(cancelled, scanProgress);
  return refreshed;
}

bool BookOrbitHomeSync::hasPendingCovers() const {
  return refreshed && !stopped() && BookOrbitHomeStore::hasPendingCovers(*plan);
}

void BookOrbitHomeSync::decodeCovers() {
  if (refreshed && !stopped()) BookOrbitHomeStore::decodePendingCovers(cancelled, *plan);
}
