#pragma once

#include "BookOrbitHomeLayout.h"
#include "BookOrbitHomePagesStore.h"
#include "BookOrbitHomeStore.h"

class GfxRenderer;

// Which covers the BookOrbit Home's pages draw, and at which sizes, from the widgets in
// their slots: Home prepares the card's covers from it, the syncs the server's.
namespace BookOrbitHomeCovers {

void addPage(const BookOrbitHomeLayout::Grid& grid, const BookOrbitHomePages::Page& page,
             BookOrbitHomeStore::CoverPlan& plan);

// The pages as Home shows them once a sync has written its snapshot, read from the card.
// trackedStats is SETTINGS.shouldTrackReadingStats(), read by the caller (see
// BookOrbitHomeUi::begin()).
BookOrbitHomeStore::CoverPlan forSync(const GfxRenderer& renderer, bool trackedStats);

}  // namespace BookOrbitHomeCovers
