#pragma once

#include <cstdint>

#include "BookOrbitHomeLayout.h"
#include "BookOrbitHomeStops.h"
#include "BookOrbitHomeTiles.h"
#include "components/themes/BaseTheme.h"

class BookOrbitHomeModel;
class GfxRenderer;

// What a widget lays out and draws from, built for one call.
struct BookOrbitHomePageContext {
  GfxRenderer& renderer;
  BookOrbitHomeTiles tiles;
  const BookOrbitHomeModel& model;
  const BookOrbitHomeLayout::Grid& grid;
  bool showRing;  // button boards ring the selected stop; touch boards draw none
};

// Where a widget goes: its rect on screen and its size in grid cells.
struct BookOrbitHomeTile {
  Rect rect;
  uint8_t columns;
  uint8_t rows;
};

// Each widget draws itself in its tile, and adds its stops in the order the buttons walk
// them. Both read the same rects, so each family keeps its widgets in one file.
using BookOrbitHomeDrawFn = void (*)(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile);
using BookOrbitHomeStopsFn = void (*)(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile,
                                      BookOrbitHomeStops& stops);

// The book being read, the others, and the reading habits that go with them.
namespace BookOrbitHomeReadingWidgets {
void drawCurrentBook(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile);
void currentBookStops(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile,
                      BookOrbitHomeStops& stops);
void drawAlsoReading(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile);
void alsoReadingStops(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile,
                      BookOrbitHomeStops& stops);
void drawStreak(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile);
void drawWeek(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile);
void drawGoal(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile);
void drawBookOrbit(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile);
void bookOrbitStops(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile, BookOrbitHomeStops& stops);
}  // namespace BookOrbitHomeReadingWidgets

// The server's shelves and catalog, and what the card holds.
namespace BookOrbitHomeLibraryWidgets {
void drawShelf1(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile);
void shelf1Stops(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile, BookOrbitHomeStops& stops);
void drawShelf2(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile);
void shelf2Stops(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile, BookOrbitHomeStops& stops);
void drawCatalog(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile);
void catalogStops(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile, BookOrbitHomeStops& stops);
void drawAuthors(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile);
void authorsStops(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile, BookOrbitHomeStops& stops);
void drawSeries(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile);
void seriesStops(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile, BookOrbitHomeStops& stops);
void drawCard(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile);
void cardStops(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile, BookOrbitHomeStops& stops);
}  // namespace BookOrbitHomeLibraryWidgets

// The year's heatmap, the forecast, when and how reading happens, and the server's
// badge and highlight of the day.
namespace BookOrbitHomeStatsWidgets {
void drawYear(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile);
void yearStops(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile, BookOrbitHomeStops& stops);
void drawForecast(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile);
void forecastStops(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile, BookOrbitHomeStops& stops);
void drawTimeOfDay(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile);
void drawWeekdays(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile);
void drawRecords(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile);
void drawActivity(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile);
void drawHighlight(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile);
void highlightStops(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile, BookOrbitHomeStops& stops);
void drawBadge(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile);
}  // namespace BookOrbitHomeStatsWidgets
