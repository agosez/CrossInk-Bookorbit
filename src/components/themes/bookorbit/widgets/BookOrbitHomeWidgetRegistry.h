#pragma once

#include "BookOrbitHomePagesStore.h"

class BookOrbitHomeWidget;

namespace BookOrbitHomeWidgets {

// The widget a page's slot names; null for an empty slot.
const BookOrbitHomeWidget* find(BookOrbitHomePages::Widget widget);

// Each widget's instance, defined in its own file.
// reading/: the books being read and what comes from reading them.
const BookOrbitHomeWidget& currentBook();
const BookOrbitHomeWidget& alsoReading();
const BookOrbitHomeWidget& forecast();
const BookOrbitHomeWidget& highlight();
// stats/: reading habits and records.
const BookOrbitHomeWidget& streak();
const BookOrbitHomeWidget& week();
const BookOrbitHomeWidget& goal();
const BookOrbitHomeWidget& year();
const BookOrbitHomeWidget& timeOfDay();
const BookOrbitHomeWidget& weekdays();
const BookOrbitHomeWidget& records();
const BookOrbitHomeWidget& activity();
const BookOrbitHomeWidget& badge();
// library/: the server's books, what the card holds, and the sync that links them.
const BookOrbitHomeWidget& shelf1();
const BookOrbitHomeWidget& shelf2();
const BookOrbitHomeWidget& catalog();
const BookOrbitHomeWidget& authors();
const BookOrbitHomeWidget& series();
const BookOrbitHomeWidget& card();
const BookOrbitHomeWidget& bookOrbit();

}  // namespace BookOrbitHomeWidgets
