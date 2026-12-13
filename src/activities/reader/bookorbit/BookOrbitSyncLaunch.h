#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

#include "CrossPointSettings.h"
#include "ProgressMapper.h"

class Epub;

// The book a BookOrbit network boot syncs, rebuilt from its saved progress and the restart
// payload: what the reader hands a sync it starts itself.
struct BookOrbitSyncBook {
  int spineIndex = 0;
  int pageNumber = 0;
  int totalPagesInSpine = 1;
  KOReaderPosition localProgress;
  std::string chapterName;
  std::optional<uint16_t> paragraphIndex;
  // ORIENTATION_COUNT when the reader had no orientation of its own.
  uint8_t readerOrientation = CrossPointSettings::ORIENTATION_COUNT;
};

/**
 * The two ends of the restart into a BookOrbit sync's network boot. The reader's position is
 * saved before the restart; the NetworkBootTarget::BOOKORBIT_SYNC payload carries what lives
 * only in its RAM: the paragraph anchor and a book-specific orientation, which the reader's
 * teardown restores to the global one before the sync gets control.
 */
namespace BookOrbitSyncLaunch {

// fromReader: the orientation is the reader's own; without it the sync follows the setting.
uint32_t restartPayload(std::optional<uint16_t> paragraphIndex, uint8_t orientation, bool fromReader);

// Loads epubPath and its saved position for the network boot's sync, finishing a catalog
// update the book left halfway. False, logged, when the book cannot be loaded.
bool loadBook(const std::string& epubPath, uint32_t payload, BookOrbitSyncBook& book);

// The position saved for a loaded book, as the sync sends it: what loadBook() fills in
// besides the orientation.
void readSavedPosition(const std::shared_ptr<Epub>& epub, uint32_t payload, BookOrbitSyncBook& book);

}  // namespace BookOrbitSyncLaunch
