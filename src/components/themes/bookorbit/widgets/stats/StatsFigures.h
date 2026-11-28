#pragma once

#include "components/themes/bookorbit/widgets/BookOrbitHomeWidget.h"

class BookOrbitHomeModel;

// The figures the Records and Activity widgets share: values over their labels, more of
// them as the tile grows.
namespace BookOrbitHomeStatsFigures {

// Up to eight figures with their labels, laid out by drawFigures().
struct Figures {
  static constexpr int kMax = 8;
  char text[kMax][16] = {};
  const char* labels[kMax] = {};
  const char* values[kMax] = {};
  int count = 0;

  char* add(const char* label) {
    labels[count] = label;
    values[count] = text[count];
    return text[count++];
  }
};

void addRecords(const BookOrbitHomeModel& model, Figures& figures);
void addActivity(const BookOrbitHomeModel& model, Figures& figures);

// One figure in a cell, two side by side, four in a band or a square, eight in a full
// tile: the more room, the more figures.
void drawFigures(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at, const Figures& figures);

}  // namespace BookOrbitHomeStatsFigures
