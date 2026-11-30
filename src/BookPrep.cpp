#include "BookPrep.h"

#include <Epub.h>
#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <Logging.h>

#include <string>

#include "BookOrbitDownloadIndex.h"
#include "BookOrbitNewBooks.h"
#include "CrossPointSettings.h"
#include "components/themes/BaseTheme.h"
#include "components/themes/bookorbit/BookOrbitHomeLayout.h"

namespace BookPrep {
namespace {
constexpr int NEW_BOOKS_TO_PREPARE = 5;
}  // namespace

HomeCoverSizes homeCoverSize(GfxRenderer& renderer) {
  const auto saved = renderer.getOrientation();
  renderer.setOrientation(GfxRenderer::Orientation::Portrait);
  const BookOrbitHomeLayout::Grid grid = BookOrbitHomeLayout::grid(renderer);
  const bool showStats = SETTINGS.shouldTrackReadingStats();
  const Rect hero = BookOrbitHomeLayout::coverSlot(grid, showStats, 0);
  const Rect row = BookOrbitHomeLayout::coverSlot(grid, showStats, 1);
  renderer.setOrientation(saved);
  return HomeCoverSizes{hero.width, hero.height, row.width, row.height};
}

bool hasHomeCovers(const Epub& epub, const HomeCoverSizes& sizes) {
  return Storage.exists(epub.getAdaptiveThumbBmpPath(sizes.heroWidth, sizes.heroHeight).c_str()) &&
         Storage.exists(epub.getAdaptiveThumbBmpPath(sizes.rowWidth, sizes.rowHeight).c_str());
}

bool makeHomeCovers(const Epub& epub, GfxRenderer& renderer, const HomeCoverSizes& sizes) {
  if (!epub.hasDecodableCoverImage()) return false;
  const int fontId = SETTINGS.getReaderFontId();
  const bool hero = epub.generateAdaptiveThumbBmp(sizes.heroWidth, sizes.heroHeight, &renderer, fontId);
  const bool row = epub.generateAdaptiveThumbBmp(sizes.rowWidth, sizes.rowHeight, &renderer, fontId);
  return hero && row;
}

void prepareNewBooks(GfxRenderer& renderer, bool (*stop)()) {
  BookOrbitNewBooks::Entry entries[BookOrbitNewBooks::MAX_BOOKS];
  const int count = BookOrbitNewBooks::load(entries);
  if (count <= 0) return;
  const HomeCoverSizes sizes = homeCoverSize(renderer);
  const unsigned long startMs = millis();
  int prepared = 0;
  for (int i = 0; i < count && i < NEW_BOOKS_TO_PREPARE; i++) {
    if (stop && stop()) break;
    std::string path;
    if (!BookOrbitDownloadIndex::lookup(entries[i].id, path) || !FsHelpers::hasEpubExtension(path) ||
        !Storage.exists(path.c_str())) {
      continue;
    }
    Epub epub(path, "/.crosspoint");
    const bool cached = Storage.exists((epub.getCachePath() + "/book.bin").c_str());
    if (cached && hasHomeCovers(epub, sizes)) continue;
    // The reader's own open: book.bin, the CSS it reads, and the cumulative spine sizes.
    if (!epub.load(true, SETTINGS.embeddedStyle == 0, Epub::XLocationLoadMode::Skip, true)) {
      LOG_ERR("PREP", "Could not prepare %s", path.c_str());
      continue;
    }
    makeHomeCovers(epub, renderer, sizes);
    ++prepared;
  }
  LOG_INF("PREP", "Prepared %d new book(s) in %lu ms", prepared, millis() - startMs);
}

}  // namespace BookPrep
