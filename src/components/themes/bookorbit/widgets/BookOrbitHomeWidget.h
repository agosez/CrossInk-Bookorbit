#pragma once

#include <cstdint>

#include "BookOrbitHomeStore.h"
#include "components/themes/BaseTheme.h"
#include "components/themes/bookorbit/BookOrbitHomeLayout.h"
#include "components/themes/bookorbit/BookOrbitHomeStops.h"
#include "components/themes/bookorbit/BookOrbitHomeTiles.h"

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

// The five tile sizes a layout gives, in columns by rows of the grid.
enum class BookOrbitHomeSize : uint8_t { S1x1, S2x1, S2x2, S4x1, S4x2 };

// Where a widget goes: its rect on screen, its size in grid cells, and for a shelf the
// source its slot lists.
struct BookOrbitHomeTile {
  Rect rect;
  uint8_t columns;
  uint8_t rows;
  const BookOrbitHomeShelfSource* shelf = nullptr;

  BookOrbitHomeSize size() const {
    if (columns >= 4) return rows >= 2 ? BookOrbitHomeSize::S4x2 : BookOrbitHomeSize::S4x1;
    if (columns >= 2) return rows >= 2 ? BookOrbitHomeSize::S2x2 : BookOrbitHomeSize::S2x1;
    return BookOrbitHomeSize::S1x1;
  }
};

// A widget of the BookOrbit Home. It draws itself in its tile at any of the five sizes, a
// larger one showing more rather than the same bigger, adds its stops in the order the
// buttons walk them, and lists the covers it draws. All three read the same rects, so
// each widget keeps them in its own file, under widgets/<category>/.
//
// Widgets hold no state: each is one constant instance, found by its saved id through
// BookOrbitHomeWidgets::find().
class BookOrbitHomeWidget {
 public:
  virtual void draw(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& tile) const = 0;
  // A widget nothing opens adds none.
  virtual void addStops(const BookOrbitHomePageContext&, const BookOrbitHomeTile&, BookOrbitHomeStops&) const {}
  // The covers it draws at this size, whatever the data: the syncs that fetch them plan
  // without a model. A widget without covers adds none.
  virtual void addCovers(const BookOrbitHomeLayout::Grid&, const BookOrbitHomeTile&,
                         BookOrbitHomeStore::CoverPlan&) const {}

 protected:
  constexpr BookOrbitHomeWidget() = default;
  // Never destroyed through this interface: the instances are static constants.
  ~BookOrbitHomeWidget() = default;
};
