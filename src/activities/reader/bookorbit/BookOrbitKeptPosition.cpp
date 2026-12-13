#include "BookOrbitKeptPosition.h"

#include <Epub.h>
#include <Logging.h>

#include <algorithm>
#include <optional>

#include "BookOrbitRemotePosition.h"
#include "BookOrbitSyncMarkerFile.h"
#include "activities/home/RecentBookProgress.h"
#include "activities/reader/EpubReaderUtils.h"
#include "sync/SyncFiles.h"
#include "util/BookContentId.h"

namespace BookOrbitKeptPosition {
namespace {
constexpr char FILE_NAME[] = "/bookorbit_kept.bin";
constexpr uint8_t VERSION = 1;
constexpr size_t MAX_DEVICE = 64;
constexpr size_t MAX_XPATH = 1024;

bool read(const std::string& path, KOReaderProgress& out) {
  SyncFiles::Reader reader(path.c_str());
  bool missing = false;
  if (reader.open(&missing) == SyncFiles::Reader::Source::None) {
    if (!missing) LOG_ERR("BookOrbit", "Kept position unreadable: %s", path.c_str());
    return false;
  }
  uint8_t version = 0;
  out = KOReaderProgress{};
  if (!reader.pod(version) || version != VERSION || !reader.pod(out.timestamp) || !reader.pod(out.percentage) ||
      !reader.string16(out.device, MAX_DEVICE) || !reader.string16(out.progress, MAX_XPATH)) {
    LOG_ERR("BookOrbit", "Kept position unreadable: %s", path.c_str());
    return false;
  }
  return true;
}
}  // namespace

bool keep(const std::string& bookStateDir, const KOReaderProgress& progress) {
  if (bookStateDir.empty() || progress.progress.size() > MAX_XPATH) return false;
  const std::string path = bookStateDir + FILE_NAME;
  const std::string device = progress.device.substr(0, MAX_DEVICE);
  SyncFiles::Writer writer(path.c_str());
  if (!writer.open() || !writer.pod(VERSION) || !writer.pod(progress.timestamp) || !writer.pod(progress.percentage) ||
      !writer.string16(device) || !writer.string16(progress.progress) || !writer.commit()) {
    LOG_ERR("BookOrbit", "Cannot keep the position read elsewhere: %s", path.c_str());
    return false;
  }
  return true;
}

int64_t keptAt(const std::string& bookStateDir) {
  KOReaderProgress kept;
  if (bookStateDir.empty() || !read(bookStateDir + FILE_NAME, kept)) return 0;
  return kept.timestamp;
}

bool applyOnFirstOpen(const std::shared_ptr<Epub>& epub, GfxRenderer& renderer) {
  // The name alone: a book opened for the first time has no state dir to create here.
  const std::string stateDir = BookContentId::bookStateDirName(epub->getPath());
  if (stateDir.empty()) return false;
  const std::string path = stateDir + FILE_NAME;
  KOReaderProgress kept;
  const bool found = read(path, kept);  // the reader is closed when read() returns
  // Taken whatever comes next: a file that cannot be read, or a position this book cannot
  // place, would fail every opening.
  SyncFiles::removeAll(path.c_str());
  if (!found) return false;

  // No chapter is open: the first one stands in for the density of the others.
  const CrossPointPosition position = BookOrbitRemotePosition::toLocal(epub, renderer, kept, 0, 1);
  if (!position.valid || position.spineIndex < 0 || position.spineIndex >= epub->getSpineItemsCount()) {
    LOG_ERR("BookOrbit", "Cannot place the position read elsewhere in %s", epub->getPath().c_str());
    return false;
  }
  const int pageCount = std::max(position.totalPages, position.pageNumber + 1);
  const std::optional<uint32_t> visibleTextOffset =
      position.hasVisibleTextOffset ? std::optional<uint32_t>(position.visibleTextOffset) : std::nullopt;
  if (!EpubReaderUtils::saveProgress(*epub, position.spineIndex, position.pageNumber, pageCount, visibleTextOffset)) {
    LOG_ERR("BookOrbit", "Cannot save the position read elsewhere for %s", epub->getPath().c_str());
    return false;
  }
  RecentBookProgress::saveCachedEpubPercent(*epub, position.spineIndex, position.pageNumber, pageCount);
  BookOrbitSyncMarkerFile::write(BookContentId::bookStateDir(epub->getPath()), kept.timestamp,
                                 {position.spineIndex, position.pageNumber, pageCount});
  LOG_INF("BookOrbit", "First opening at the position read on %s: spine=%d page=%d/%d", kept.device.c_str(),
          position.spineIndex, position.pageNumber, pageCount);
  return true;
}

}  // namespace BookOrbitKeptPosition
