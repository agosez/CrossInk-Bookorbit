// The catalog's series, to browse.
#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>
#include <cstdio>

#include "LinkTile.h"
#include "components/icons/bookOrbitHomeIcons.h"
#include "components/themes/bookorbit/BookOrbitHomeModel.h"
#include "components/themes/bookorbit/BookOrbitHomeText.h"
#include "components/themes/bookorbit/widgets/BookOrbitHomeWidget.h"
#include "components/themes/bookorbit/widgets/BookOrbitHomeWidgetRegistry.h"

namespace {
using Action = BookOrbitHomeStops::Action;
using BookOrbitHomeLayout::kRingOutset;
using BookOrbitHomeLayout::kTileRadius;
using BookOrbitHomeLinkTile::drawLink;

class SeriesWidget final : public BookOrbitHomeWidget {
 public:
  void draw(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at) const override;
  void addStops(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at,
                BookOrbitHomeStops& stops) const override;
};

void SeriesWidget::draw(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at) const {
  const BookOrbitHomeSnapshot* snapshot = context.model.snapshot.get();
  drawLink(context, at, tr(STR_HOME_SERIES), icon_home_series_24, snapshot ? snapshot->series : -1, nullptr,
           tr(STR_BROWSE));
}

void SeriesWidget::addStops(const BookOrbitHomePageContext&, const BookOrbitHomeTile& at,
                            BookOrbitHomeStops& stops) const {
  stops.add(at.rect, kTileRadius, kRingOutset, Action::OpenSeries);
}

}  // namespace

const BookOrbitHomeWidget& BookOrbitHomeWidgets::series() {
  static constexpr SeriesWidget kWidget;
  return kWidget;
}
