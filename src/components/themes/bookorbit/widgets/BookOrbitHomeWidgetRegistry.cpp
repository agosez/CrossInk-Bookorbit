#include "BookOrbitHomeWidgetRegistry.h"

namespace BookOrbitHomeWidgets {

const BookOrbitHomeWidget* find(const BookOrbitHomePages::Widget widget) {
  using Widget = BookOrbitHomePages::Widget;
  switch (widget) {
    case Widget::None:
    case Widget::Count:
      break;
    case Widget::CurrentBook:
      return &currentBook();
    case Widget::AlsoReading:
      return &alsoReading();
    case Widget::Streak:
      return &streak();
    case Widget::Week:
      return &week();
    case Widget::Goal:
      return &goal();
    case Widget::Forecast:
      return &forecast();
    case Widget::Year:
      return &year();
    case Widget::TimeOfDay:
      return &timeOfDay();
    case Widget::Weekdays:
      return &weekdays();
    case Widget::Records:
      return &records();
    case Widget::Activity:
      return &activity();
    case Widget::Highlight:
      return &highlight();
    case Widget::Badge:
      return &badge();
    case Widget::Shelf1:
      return &shelf1();
    case Widget::Shelf2:
      return &shelf2();
    case Widget::Catalog:
      return &catalog();
    case Widget::Authors:
      return &authors();
    case Widget::Series:
      return &series();
    case Widget::Card:
      return &card();
    case Widget::BookOrbit:
      return &bookOrbit();
  }
  return nullptr;
}

}  // namespace BookOrbitHomeWidgets
