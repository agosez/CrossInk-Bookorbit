#include "BookOrbitFinishedSync.h"

#include <BookOrbitCredentialStore.h>
#include <Epub.h>
#include <FsHelpers.h>
#include <HalStorage.h>
#include <Logging.h>

#include <cstring>
#include <utility>

#include "BookOrbitDownloadIndex.h"
#include "activities/home/BookActions.h"
#include "network/BookOrbitCatalogClient.h"

namespace {
// Empty: its presence is the record. Not named bookorbit_*, which BookContentId moves out of
// the cache folder into the book's content-keyed state folder.
constexpr char MARKER_NAME[] = "/finished_elsewhere.bin";

// In the book's cache folder, beside the stats that hold its completion. Resolving renames
// a legacy cache folder to its current name, as opening the book would.
std::string markerPath(const std::string& bookPath) {
  return Epub::resolveCachePathForFilePath(bookPath, "/.crosspoint") + MARKER_NAME;
}

bool writeMarker(const std::string& marker) {
  const std::string folder = marker.substr(0, marker.find_last_of('/'));
  if (!Storage.exists(folder.c_str()) && !Storage.mkdir(folder.c_str())) {
    LOG_ERR("BookOrbit", "Cannot create %s", folder.c_str());
    return false;
  }
  FsFile file = Storage.open(marker.c_str(), O_WRONLY | O_CREAT | O_TRUNC);
  if (!file) {
    LOG_ERR("BookOrbit", "Cannot write %s", marker.c_str());
    return false;
  }
  file.close();
  return true;
}
}  // namespace

void BookOrbitFinishedSync::fetch() {
  paths.clear();
  titles.clear();
  states.fill(ServerState::Unlisted);
  if (!BOOKORBIT_STORE.hasCredentials()) return;

  // The catalog only delivers EPUBs.
  paths.reserve(MAX_BOOKS);
  titles.reserve(MAX_BOOKS);
  for (const RecentBook& book : RECENT_BOOKS.getBooks()) {
    if (paths.size() >= MAX_BOOKS) break;
    if (!FsHelpers::hasEpubExtension(book.path) || RecentBooksStore::isMissing(book) ||
        BookActions::isBookCompletedForList(book.path)) {
      continue;
    }
    paths.push_back(book.path);
    titles.push_back(book.title);
  }
  if (paths.empty()) return;

  // Only the catalog's downloads have a server id.
  std::array<int64_t, MAX_BOOKS> ids{};
  BookOrbitDownloadIndex::bookIdsForPaths(paths.data(), paths.size(), ids.data());
  size_t count = 0;
  for (size_t i = 0; i < paths.size(); i++) {
    if (ids[i] == 0) continue;
    if (count != i) {
      ids[count] = ids[i];
      paths[count] = std::move(paths[i]);
      titles[count] = std::move(titles[i]);
    }
    count++;
  }
  paths.resize(count);
  titles.resize(count);
  if (count == 0) return;

  const bool fetched = BookOrbitCatalogClient::fetchReadStatuses(
      ids.data(), count,
      [](const size_t index, const char* status, uint32_t, void* context) {
        auto& found = *static_cast<std::array<ServerState, MAX_BOOKS>*>(context);
        found[index] = std::strcmp(status, "read") == 0 ? ServerState::Read : ServerState::NotRead;
      },
      &states);
  if (!fetched) {
    paths.clear();  // the next sync asks again
    titles.clear();
    return;
  }
  LOG_INF("BookOrbit", "Read statuses of %u recent books fetched", static_cast<unsigned>(count));
}

void BookOrbitFinishedSync::apply(bool (*cancelled)()) {
  size_t finished = 0;
  for (size_t i = 0; i < paths.size(); i++) {
    if (cancelled != nullptr && cancelled()) break;
    if (states[i] == ServerState::Unlisted) continue;
    const std::string marker = markerPath(paths[i]);
    const bool applied = Storage.exists(marker.c_str());
    if (states[i] == ServerState::NotRead) {
      // Being read again, wherever: its next finish is a new one.
      if (applied && Storage.remove(marker.c_str())) {
        LOG_INF("BookOrbit", "Read again, earlier finish forgotten: %s", paths[i].c_str());
      }
      continue;
    }
    if (applied) {
      // Finished by an earlier sync, and marked unfinished here since.
      LOG_INF("BookOrbit", "Finish already applied, left unfinished: %s", paths[i].c_str());
      continue;
    }
    // First, so that a move to /Read takes it along with the cache folder.
    if (!writeMarker(marker)) continue;
    if (!BookActions::markBookFinishedElsewhere(paths[i], titles[i])) {
      LOG_ERR("BookOrbit", "Cannot mark %s finished", paths[i].c_str());
      Storage.remove(marker.c_str());
      continue;
    }
    LOG_INF("BookOrbit", "Read to the end elsewhere, marked finished: %s", paths[i].c_str());
    finished++;
  }
  if (finished > 0) LOG_INF("BookOrbit", "Marked %u books finished elsewhere", static_cast<unsigned>(finished));
  paths.clear();
  titles.clear();
}
