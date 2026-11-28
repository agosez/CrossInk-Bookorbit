#include "BookOrbitHomeCovers.h"

#include "BookOrbitHomeStops.h"
#include "components/themes/bookorbit/widgets/BookOrbitHomeWidget.h"
#include "components/themes/bookorbit/widgets/BookOrbitHomeWidgetRegistry.h"

namespace BookOrbitHomeCovers {

void addPage(const BookOrbitHomeLayout::Grid& grid, const BookOrbitHomePages::Page& page,
             BookOrbitHomeStore::CoverPlan& plan) {
  for (int slot = 0; slot < BookOrbitHomePages::slotCount(page.layout); slot++) {
    const BookOrbitHomeWidget* widget = BookOrbitHomeWidgets::find(page.widgets[slot]);
    if (widget == nullptr) continue;
    const BookOrbitHomePages::Slot cells = BookOrbitHomePages::slotAt(page.layout, slot);
    widget->addCovers(grid, BookOrbitHomeTile{BookOrbitHomeLayout::slotRect(grid, cells), cells.columns, cells.rows},
                      plan);
  }
}

BookOrbitHomeStore::CoverPlan forSync(const GfxRenderer& renderer, const bool trackedStats) {
  BookOrbitHomePages::Config config;
  BookOrbitHomePages::load(config);
  // The badge and the highlight of the day only choose between widgets without covers.
  BookOrbitHomePages::DefaultInputs inputs;
  inputs.stats = trackedStats;
  const BookOrbitHomeLayout::Grid grid = BookOrbitHomeLayout::grid(renderer);
  BookOrbitHomeStore::CoverPlan plan;
  for (int page = 0; page < BookOrbitHomePages::kPageCount; page++) {
    // Library shows once there is a snapshot, which the sync writes; Stats needs tracked
    // reading; either can be hidden (BookOrbitHomeUi::pageShown()).
    if (page == static_cast<int>(BookOrbitHomeStops::Page::Stats) && !trackedStats) continue;
    if ((config.flags[page] & BookOrbitHomePages::PAGE_HIDDEN) != 0) continue;
    addPage(grid, BookOrbitHomePages::shownPage(config, page, inputs), plan);
  }
  return plan;
}

}  // namespace BookOrbitHomeCovers
