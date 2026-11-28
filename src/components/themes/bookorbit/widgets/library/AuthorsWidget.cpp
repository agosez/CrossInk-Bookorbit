// The catalog's authors, to browse.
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

class AuthorsWidget final : public BookOrbitHomeWidget {
 public:
  void draw(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at) const override;
  void addStops(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at,
                BookOrbitHomeStops& stops) const override;
};

void AuthorsWidget::draw(const BookOrbitHomePageContext& context, const BookOrbitHomeTile& at) const {
  const BookOrbitHomeSnapshot* snapshot = context.model.snapshot.get();
  drawLink(context, at, tr(STR_HOME_AUTHORS), icon_home_authors_24, snapshot ? snapshot->authors : -1, nullptr,
           tr(STR_BROWSE));
}

void AuthorsWidget::addStops(const BookOrbitHomePageContext&, const BookOrbitHomeTile& at,
                             BookOrbitHomeStops& stops) const {
  stops.add(at.rect, kTileRadius, kRingOutset, Action::OpenAuthors);
}

}  // namespace

const BookOrbitHomeWidget& BookOrbitHomeWidgets::authors() {
  static constexpr AuthorsWidget kWidget;
  return kWidget;
}
