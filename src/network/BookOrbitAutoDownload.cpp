#include "BookOrbitAutoDownload.h"

#include <Arduino.h>
#include <HalGPIO.h>
#include <HalPowerManager.h>
#include <HalStorage.h>
#include <KOReaderSyncClient.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#include "BookOrbitCatalogClient.h"
#include "BookOrbitCredentialStore.h"
#include "BookOrbitDownloadIndex.h"
#include "BookOrbitNewBooks.h"
#include "activities/browser/bookorbit/BookOrbitCatalogDownload.h"

namespace BookOrbitAutoDownload {
namespace {
constexpr char SEEN_PATH[] = "/.crosspoint/bookorbit_auto_download.bin";
constexpr char SEEN_MAGIC[4] = {'B', 'O', 'A', '1'};
// The last pass in one line, for a look at the card when no serial log is at hand.
constexpr char LAST_PASS_PATH[] = "/.crosspoint/bookorbit_auto_download_last.txt";
// Enough for a large library: the ids live in RAM while a pass runs.
constexpr size_t MAX_SEEN = 8192;
// Three requests for a library of a few hundred books, where the catalog's page takes 13.
constexpr int LIST_PAGE_SIZE = 100;
constexpr uint64_t MIN_FREE_BYTES = 512ULL * 1024ULL * 1024ULL;
constexpr uint16_t MIN_BATTERY_PERCENT = 15;

bool (*stopRequested)() = nullptr;

class QuietReporter final : public BookOrbitCatalogDownload::Reporter {
 public:
  void releaseForTransfer() override {}
  void reportProgress(size_t, size_t, bool) override {}
  bool cancelRequested() override { return stopRequested != nullptr && stopRequested(); }
};

// The books seen on the card, sorted for lookups.
std::vector<int64_t> loadSeen() {
  std::vector<int64_t> seen;
  if (!Storage.exists(SEEN_PATH)) return seen;
  FsFile file;
  if (!Storage.openFileForRead("BOAD", SEEN_PATH, file)) return seen;
  char magic[sizeof(SEEN_MAGIC)] = {};
  uint32_t count = 0;
  if (file.read(magic, sizeof(magic)) == static_cast<int>(sizeof(magic)) &&
      memcmp(magic, SEEN_MAGIC, sizeof(SEEN_MAGIC)) == 0 &&
      file.read(&count, sizeof(count)) == static_cast<int>(sizeof(count))) {
    count = std::min<uint32_t>(count, MAX_SEEN);
    seen.resize(count);
    const int bytes = static_cast<int>(count * sizeof(int64_t));
    if (count > 0 && file.read(seen.data(), bytes) != bytes) seen.clear();
  }
  file.close();
  std::sort(seen.begin(), seen.end());
  return seen;
}

void saveSeen(const std::vector<int64_t>& seen) {
  FsFile file;
  if (!Storage.openFileForWrite("BOAD", SEEN_PATH, file)) {
    LOG_ERR("BOAD", "Could not write %s", SEEN_PATH);
    return;
  }
  const uint32_t count = static_cast<uint32_t>(std::min(seen.size(), MAX_SEEN));
  const size_t bytes = count * sizeof(int64_t);
  const bool ok = file.write(SEEN_MAGIC, sizeof(SEEN_MAGIC)) == sizeof(SEEN_MAGIC) &&
                  file.write(&count, sizeof(count)) == sizeof(count) &&
                  (count == 0 || file.write(seen.data(), bytes) == bytes);
  file.close();
  if (!ok) LOG_ERR("BOAD", "Short write on %s", SEEN_PATH);
}

bool isSeen(const std::vector<int64_t>& seen, const int64_t id) {
  return std::binary_search(seen.begin(), seen.end(), id);
}

void markSeen(std::vector<int64_t>& seen, const int64_t id) {
  const auto at = std::lower_bound(seen.begin(), seen.end(), id);
  if (at == seen.end() || *at != id) seen.insert(at, id);
}

// The admission budget every other TLS session of the sleep sync uses (positions, stats, the
// Home refresh): a download is one more such session. This used to ask for a 48 KB block, which
// the internal heap left by Wi-Fi and the sync's earlier steps rarely had on the X4 Classic, so
// each pass stopped before its first book while the rest of the sync went through.
bool heapTooLow() {
  return ESP.getFreeHeap() < KOReaderSyncClient::MIN_FREE_HEAP_FOR_TLS ||
         ESP.getMaxAllocHeap() < KOReaderSyncClient::MIN_MAX_ALLOC_HEAP_FOR_TLS;
}

bool batteryTooLow() {
  const uint16_t battery = powerManager.getBatteryPercentage();
  return battery < MIN_BATTERY_PERCENT && !gpio.isUsbConnected();
}

// Free bytes on the card once per pass (FAT32 counts slowly), 0 total when it cannot tell.
struct Space {
  bool known = false;
  uint64_t freeBytes = 0;
};

Space measureSpace() {
  Space space;
  const uint64_t total = Storage.totalBytes();
  if (total == 0) return space;
  const uint64_t used = Storage.usedBytes();
  space.known = true;
  space.freeBytes = total > used ? total - used : 0;
  return space;
}

enum class Fetched : uint8_t { Downloaded, AlreadyThere, Skipped, Failed, Stopped, CardFull };

Fetched download(const BookOrbitCatalogBook& book, Space& space) {
  BookOrbitBookDetail detail;
  if (!BookOrbitCatalogClient::fetchBookDetail(book.id, detail)) return Fetched::Failed;
  BookOrbitCatalogFile file;
  if (!BookOrbitCatalogDownload::findEpubFile(detail, file)) return Fetched::Skipped;
  if (space.known && (space.freeBytes < file.sizeBytes || space.freeBytes - file.sizeBytes < MIN_FREE_BYTES)) {
    return Fetched::CardFull;
  }
  const std::string path = BookOrbitCatalogDownload::destination(detail, file);
  if (BookOrbitCatalogDownload::isAlreadyAt(path, file)) {
    BookOrbitDownloadIndex::record(book.id, path);
    return Fetched::AlreadyThere;
  }
  if (Storage.exists(path.c_str())) {
    // Another file holds the place: left for the device scan or the catalog to sort out.
    LOG_INF("BOAD", "Book %lld: %s holds another file", static_cast<long long>(book.id), path.c_str());
    return Fetched::Skipped;
  }
  if (!BookOrbitCatalogDownload::makeFolders(path)) return Fetched::Failed;
  QuietReporter reporter;
  const HttpDownloader::DownloadError result =
      BookOrbitCatalogDownload::transfer(book.id, file.id, file.downloadVariant, path, reporter);
  if (result == HttpDownloader::ABORTED) return Fetched::Stopped;
  if (result == HttpDownloader::INSUFFICIENT_SPACE) return Fetched::CardFull;
  if (result != HttpDownloader::OK) return Fetched::Failed;
  if (space.known) space.freeBytes = space.freeBytes > file.sizeBytes ? space.freeBytes - file.sizeBytes : 0;
  BookOrbitNewBooks::add(static_cast<int32_t>(book.id), detail.title.c_str(), book.addedAt);
  LOG_INF("BOAD", "Downloaded book %lld to %s", static_cast<long long>(book.id), path.c_str());
  return Fetched::Downloaded;
}

void saveLastPass(const char* line) {
  FsFile file;
  if (!Storage.openFileForWrite("BOAD", LAST_PASS_PATH, file)) return;  // logged by the storage layer
  const size_t length = strlen(line);
  if (file.write(line, length) != length || file.write("\n", 1) != 1)
    LOG_ERR("BOAD", "Short write on %s", LAST_PASS_PATH);
  file.close();
}

}  // namespace

void forget() { Storage.remove(SEEN_PATH); }

Summary run(bool (*stop)()) {
  Summary summary;
  if (!BOOKORBIT_STORE.getAutoDownload() || !BOOKORBIT_STORE.hasCredentials()) return summary;
  stopRequested = stop;
  const unsigned long startMs = millis();
  std::vector<int64_t> seen = loadSeen();
  const size_t seenBefore = seen.size();
  Space space = measureSpace();
  bool halted = false;
  const char* why = "done";

  BookOrbitBookQuery query;
  query.sort = "recently_added";  // newest first
  for (int page = 1; !halted; page++) {
    BookOrbitBookPage listing;
    if (!BookOrbitCatalogClient::fetchBooks(query, page, listing, LIST_PAGE_SIZE)) {
      halted = true;
      why = "the listing failed";
      break;
    }
    if (listing.books.empty()) break;
    // One pass over the download index for the page's books on the card.
    std::vector<std::string> paths(listing.books.size());
    BookOrbitCatalogDownload::findOnDevice(listing.books, paths.data());
    for (size_t i = 0; i < listing.books.size() && !halted; i++) {
      const BookOrbitCatalogBook& book = listing.books[i];
      summary.listed++;
      if (!paths[i].empty()) {
        markSeen(seen, book.id);
        continue;
      }
      if (isSeen(seen, book.id)) continue;  // deleted from the card: stays deleted
      if (stop != nullptr && stop()) {
        halted = true;
        why = "a wake press";
      } else if (batteryTooLow()) {
        halted = true;
        why = "the battery is low";
      } else if (heapTooLow()) {
        halted = true;
        why = "the heap is low";
      }
      if (halted) break;
      switch (download(book, space)) {
        case Fetched::Downloaded:
          summary.downloaded++;
          markSeen(seen, book.id);
          break;
        case Fetched::AlreadyThere:
          markSeen(seen, book.id);
          break;
        case Fetched::Skipped:
        case Fetched::Failed:
          break;  // tried again next sleep
        case Fetched::Stopped:
          halted = true;
          why = "a wake press";
          break;
        case Fetched::CardFull:
          halted = true;
          why = "the card is nearly full";
          break;
      }
    }
    const int pageSize = std::max(listing.pageSize, 1);
    if (page * pageSize >= listing.total) break;
  }
  stopRequested = nullptr;
  summary.complete = !halted;
  if (seen.size() != seenBefore || summary.downloaded > 0) saveSeen(seen);
  char line[192];
  snprintf(line, sizeof(line),
           "Download Missing Books: %u listed, %u downloaded, stopped for %s (%lu ms, free=%u maxAlloc=%u, "
           "card free=%llu MB)",
           static_cast<unsigned>(summary.listed), static_cast<unsigned>(summary.downloaded), why, millis() - startMs,
           ESP.getFreeHeap(), ESP.getMaxAllocHeap(),
           space.known ? static_cast<unsigned long long>(space.freeBytes / (1024ULL * 1024ULL)) : 0ULL);
  LOG_INF("BOAD", "%s", line);
  saveLastPass(line);
  return summary;
}

}  // namespace BookOrbitAutoDownload
