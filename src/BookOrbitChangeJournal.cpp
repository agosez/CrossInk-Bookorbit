#include "BookOrbitChangeJournal.h"

#include <Logging.h>

#include <algorithm>
#include <cctype>

#include "sync/SyncFiles.h"

namespace BookOrbitChangeJournal {
namespace {
constexpr const char* PATH = "/.crosspoint/bookorbit_changed.bin";
constexpr uint8_t VERSION = 1;
constexpr size_t MAX_PATH_LENGTH = 1024;

// FsHelpers::hasEpubExtension() without its Arduino String overloads, which the native tests
// of the files that call note() do not have.
bool isEpub(const std::string& path) {
  static constexpr char EXTENSION[] = ".epub";
  constexpr size_t length = sizeof(EXTENSION) - 1;
  if (path.size() <= length) return false;
  for (size_t i = 0; i < length; i++) {
    if (std::tolower(static_cast<unsigned char>(path[path.size() - length + i])) != EXTENSION[i]) return false;
  }
  return true;
}

// The whole list: at most MAX_BOOKS paths, read and rewritten at once.
bool readAll(std::vector<std::string>& out) {
  out.clear();
  SyncFiles::Reader reader(PATH);
  bool missing = false;
  if (reader.open(&missing) == SyncFiles::Reader::Source::None) {
    if (!missing) LOG_ERR("BookOrbit", "Change list and its backup unreadable; starting a new one");
    return missing;
  }
  uint8_t version = 0;
  if (!reader.pod(version) || version != VERSION) {
    LOG_ERR("BookOrbit", "Unknown change list version %u; starting a new one", static_cast<unsigned>(version));
    return false;
  }
  out.reserve(MAX_BOOKS);
  std::string path;
  while (!reader.atEnd() && out.size() < MAX_BOOKS) {
    if (!reader.string16(path, MAX_PATH_LENGTH)) {
      LOG_ERR("BookOrbit", "Change list entry unreadable; keeping the %u before it", (unsigned)out.size());
      break;
    }
    out.push_back(path);
  }
  return true;
}

bool writeAll(const std::vector<std::string>& paths) {
  SyncFiles::Writer writer(PATH);
  if (!writer.open() || !writer.pod(VERSION)) return false;
  const bool written =
      std::all_of(paths.begin(), paths.end(), [&writer](const std::string& path) { return writer.string16(path); });
  return written && writer.commit();
}
}  // namespace

void note(const std::string& bookPath) {
  if (bookPath.size() > MAX_PATH_LENGTH || !isEpub(bookPath)) return;
  std::vector<std::string> paths;
  readAll(paths);
  if (std::find(paths.begin(), paths.end(), bookPath) != paths.end()) return;
  if (paths.size() >= MAX_BOOKS) paths.erase(paths.begin());
  paths.push_back(bookPath);
  if (!writeAll(paths)) LOG_ERR("BookOrbit", "Cannot add %s to the change list", bookPath.c_str());
}

void forget(const std::string& bookPath) {
  std::vector<std::string> paths;
  if (!readAll(paths)) return;
  const auto entry = std::find(paths.begin(), paths.end(), bookPath);
  if (entry == paths.end()) return;
  paths.erase(entry);
  if (!writeAll(paths)) LOG_ERR("BookOrbit", "Cannot take %s off the change list", bookPath.c_str());
}

void renamePath(const std::string& from, const std::string& to) {
  if (from == to) return;
  std::vector<std::string> paths;
  if (!readAll(paths)) return;
  const auto entry = std::find(paths.begin(), paths.end(), from);
  if (entry == paths.end()) return;
  if (std::find(paths.begin(), paths.end(), to) != paths.end()) {
    paths.erase(entry);
  } else {
    *entry = to;
  }
  if (!writeAll(paths)) LOG_ERR("BookOrbit", "Change list entry not renamed (non-fatal)");
}

void removePath(const std::string& bookPath) { forget(bookPath); }

std::vector<std::string> books() {
  std::vector<std::string> paths;
  readAll(paths);
  return paths;
}

}  // namespace BookOrbitChangeJournal
