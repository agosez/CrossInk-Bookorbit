#include "BookOrbitSyncLaunch.h"

#include <Epub.h>
#include <Logging.h>

#include <algorithm>
#include <memory>

#include "SilentRestart.h"
#include "activities/reader/EpubReaderUtils.h"
#include "util/BookUpdateMigration.h"

namespace BookOrbitSyncLaunch {

uint32_t restartPayload(const std::optional<uint16_t> paragraphIndex, const uint8_t orientation,
                        const bool fromReader) {
  // Orientation rides one-based so 0 keeps meaning "no reader override".
  static_assert(CrossPointSettings::ORIENTATION_COUNT <=
                    (BOOKORBIT_SYNC_PAYLOAD_ORIENTATION_MASK >> BOOKORBIT_SYNC_PAYLOAD_ORIENTATION_SHIFT),
                "orientation payload field too small");
  const uint32_t orientationPayload =
      fromReader ? (static_cast<uint32_t>(orientation) + 1) << BOOKORBIT_SYNC_PAYLOAD_ORIENTATION_SHIFT : 0;
  return orientationPayload | (paragraphIndex ? (BOOKORBIT_SYNC_PAYLOAD_HAS_PARAGRAPH | *paragraphIndex) : 0);
}

bool loadBook(const std::string& epubPath, const uint32_t payload, BookOrbitSyncBook& book) {
  // A catalog update this book has not finished (see ReaderActivity::loadEpub): the sync must
  // see the state under the new copy's hash, and no highlight whose chapter changed.
  if (BookUpdateMigration::pending(epubPath)) BookUpdateMigration::begin(epubPath, /*renderCacheIsOld=*/false);
  auto epub = std::make_shared<Epub>(epubPath, "/.crosspoint");
  if (!epub->load(true, SETTINGS.embeddedStyle == 0)) {
    LOG_ERR("BookOrbit", "Failed to load EPUB for global BookOrbit sync: %s", epubPath.c_str());
    return false;
  }
  BookUpdateMigration::finish(*epub);

  epub->setupCacheDir();
  readSavedPosition(epub, payload, book);

  // One-based in the payload; 0 means the sync ran without a reader orientation
  // override and follows the global setting (see SilentRestart.h).
  const uint32_t orientationBits =
      (payload & BOOKORBIT_SYNC_PAYLOAD_ORIENTATION_MASK) >> BOOKORBIT_SYNC_PAYLOAD_ORIENTATION_SHIFT;
  book.readerOrientation = orientationBits > 0 && orientationBits <= CrossPointSettings::ORIENTATION_COUNT
                               ? static_cast<uint8_t>(orientationBits - 1)
                               : CrossPointSettings::ORIENTATION_COUNT;
  return true;
}

void readSavedPosition(const std::shared_ptr<Epub>& epub, const uint32_t payload, BookOrbitSyncBook& book) {
  EpubReaderUtils::Progress progress;
  if (EpubReaderUtils::loadProgress(*epub, progress, "BookOrbit")) {
    book.spineIndex = progress.spineIndex;
    book.pageNumber = progress.pageNumber;
    if (progress.hasPageCount) {
      book.totalPagesInSpine = std::max(1, progress.pageCount);
    }
  }

  if (book.spineIndex < 0 || book.spineIndex >= epub->getSpineItemsCount()) {
    book.spineIndex = 0;
  }

  CrossPointPosition localPos = {book.spineIndex, book.pageNumber, book.totalPagesInSpine};
  if (progress.hasVisibleTextOffset) {
    localPos.visibleTextOffset = progress.visibleTextOffset;
    localPos.hasVisibleTextOffset = true;
  }
  if ((payload & BOOKORBIT_SYNC_PAYLOAD_HAS_PARAGRAPH) != 0) {
    book.paragraphIndex = static_cast<uint16_t>(payload & 0xFFFFu);
    localPos.paragraphIndex = *book.paragraphIndex;
    localPos.hasParagraphIndex = true;
  }
  book.localProgress = ProgressMapper::toKOReader(epub, localPos);
  const int tocIdx = epub->getTocIndexForSpineIndex(book.spineIndex);
  book.chapterName = (tocIdx >= 0) ? epub->getTocItem(tocIdx).title : "";
}

}  // namespace BookOrbitSyncLaunch
