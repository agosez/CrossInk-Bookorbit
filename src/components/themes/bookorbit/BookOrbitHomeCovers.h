#pragma once

#include "BookOrbitHomeLayout.h"
#include "BookOrbitHomePagesStore.h"
#include "BookOrbitHomeStore.h"

class GfxRenderer;
struct BookOrbitHomeTile;

// Which shelves the BookOrbit Home's pages list and which covers they draw, at which
// sizes, from the widgets in their slots: Home prepares the card's covers from it, the
// syncs fetch the server's.
namespace BookOrbitHomeCovers {

// The source a Shelf slot lists: one of the customised pages' own, or one the BookOrbit
// settings chose for the Library page. The reference stays valid with config.
const BookOrbitHomeShelfSource& shelfSource(const BookOrbitHomePages::Config& config, uint8_t shelf);

// A slot's tile, with its source for a Shelf.
BookOrbitHomeTile slotTile(const BookOrbitHomeLayout::Grid& grid, const BookOrbitHomePages::Config& config,
                           const BookOrbitHomePages::Page& page, int slot);

void addPage(const BookOrbitHomeLayout::Grid& grid, const BookOrbitHomePages::Config& config,
             const BookOrbitHomePages::Page& page, BookOrbitHomeStore::CoverPlan& plan);

// The pages as Home shows them once a sync has written its snapshot, read from the card.
// trackedStats is SETTINGS.shouldTrackReadingStats(), read by the caller (see
// BookOrbitHomeUi::begin()).
void forSync(const GfxRenderer& renderer, bool trackedStats, BookOrbitHomeStore::CoverPlan& out);

}  // namespace BookOrbitHomeCovers
