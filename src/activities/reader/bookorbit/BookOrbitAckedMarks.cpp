#include "BookOrbitAckedMarks.h"

#include <HalStorage.h>
#include <Logging.h>
#include <MD5Builder.h>

#include <algorithm>

#include "BookmarkStore.h"
#include "ClippingStore.h"
#include "sync/SyncFiles.h"
#include "util/BookContentId.h"

namespace BookOrbitAckedMarks {
namespace {
constexpr char FILE_NAME[] = "/bookorbit_acked.bin";
constexpr uint8_t VERSION = 1;
constexpr size_t DIGEST_LENGTH = 32;

struct Digests {
  std::string highlights, bookmarks;  // empty: no store
};

bool fileDigest(const std::string& path, std::string& out) {
  HalFile file;
  if (!Storage.openFileForRead("BookOrbit", path, file)) return false;
  MD5Builder digest;
  digest.begin();
  uint8_t bytes[256];
  uint64_t left = file.fileSize64();
  bool ok = true;
  while (ok && left) {
    const size_t count = std::min<uint64_t>(left, sizeof(bytes));
    ok = file.read(bytes, count) == static_cast<int>(count);
    if (ok) digest.add(bytes, count);
    left -= count;
  }
  file.close();
  if (!ok) {
    LOG_ERR("BookOrbit", "Cannot read %s", path.c_str());
    return false;
  }
  digest.calculate();
  out = digest.toString().c_str();
  return true;
}

// An empty store can also carry a deletion to send, so its bytes count, not its entries.
bool storeDigest(const std::string& path, std::string& out) {
  if (Storage.exists((path + ".tmp").c_str()) || Storage.exists((path + ".rename.bak").c_str())) return false;
  if (Storage.exists(path.c_str())) return fileDigest(path, out);
  const std::string backup = path + ".bak";
  if (Storage.exists(backup.c_str())) return fileDigest(backup, out);
  out.clear();
  return true;
}

// A missing file is a book nothing was ever sent for. False: unreadable.
bool read(const std::string& path, Digests& out) {
  SyncFiles::Reader reader(path.c_str());
  bool missing = false;
  if (reader.open(&missing) == SyncFiles::Reader::Source::None) return missing;
  uint8_t version = 0;
  return reader.pod(version) && version == VERSION && reader.string16(out.highlights, DIGEST_LENGTH) &&
         reader.string16(out.bookmarks, DIGEST_LENGTH);
}
}  // namespace

void record(const std::string& documentHash, const bool highlights, const bool bookmarks) {
  if ((!highlights && !bookmarks) || documentHash.empty()) return;
  const std::string dir = BookContentId::stateDirNameForHash(documentHash);
  const std::string path = dir + FILE_NAME;
  Digests saved;
  // Unreadable: starts over, and the kind not sent this time is no longer vouched for.
  if (!read(path, saved)) saved = {};
  Digests now = saved;
  if (highlights && !storeDigest(ClippingStore::storePathForHash(documentHash), now.highlights)) return;
  if (bookmarks && !storeDigest(BookmarkStore::storePathForHash(documentHash), now.bookmarks)) return;
  if (now.highlights == saved.highlights && now.bookmarks == saved.bookmarks) return;
  SyncFiles::Writer writer(path.c_str());
  if ((!Storage.exists(dir.c_str()) && !Storage.mkdir(dir.c_str())) || !writer.open() || !writer.pod(VERSION) ||
      !writer.string16(now.highlights) || !writer.string16(now.bookmarks) || !writer.commit()) {
    LOG_ERR("BookOrbit", "Cannot record the highlights and bookmarks sent: %s", path.c_str());
  }
}

bool upToDate(const std::string& documentHash) {
  Digests saved;
  Digests now;
  return !documentHash.empty() && read(BookContentId::stateDirNameForHash(documentHash) + FILE_NAME, saved) &&
         storeDigest(ClippingStore::storePathForHash(documentHash), now.highlights) &&
         storeDigest(BookmarkStore::storePathForHash(documentHash), now.bookmarks) &&
         now.highlights == saved.highlights && now.bookmarks == saved.bookmarks;
}

}  // namespace BookOrbitAckedMarks
