#include "UpdateNotice.h"

#include "AppCapabilities.h"

#if CROSSINK_APP_SLEEP_UPDATE_CHECK

#include <Arduino.h>
#include <HalStorage.h>
#include <Logging.h>

#include "AppVersion.h"
#include "network/OtaUpdater.h"

namespace UpdateNotice {
namespace {

constexpr char NOTICE_DIR[] = "/.crosspoint";
// A tag line, its newline, the flag and its newline, plus room to spot an oversized file.
constexpr size_t MAX_FILE_BYTES = MAX_TAG_LENGTH + 4;

bool save(const Notice& notice) {
  const std::string text = serialize(notice);
  if (text.empty()) {
    LOG_ERR("UPD", "Update notice: tag cannot be stored (%u bytes)", static_cast<unsigned>(notice.tag.size()));
    return false;
  }
  if (!Storage.ensureDirectoryExists(NOTICE_DIR)) {
    LOG_ERR("UPD", "Update notice: no %s directory", NOTICE_DIR);
    return false;
  }
  HalFile file;
  if (!Storage.openFileForWrite("UPD", PATH, file)) return false;
  const bool written = file.write(text.data(), text.size()) == text.size();
  const bool closed = file.close();
  if (!written || !closed) {
    LOG_ERR("UPD", "Update notice: could not write %s", PATH);
    return false;
  }
  return true;
}

void clear() {
  if (Storage.exists(PATH) && !Storage.remove(PATH)) LOG_ERR("UPD", "Update notice: could not remove %s", PATH);
}

}  // namespace

bool load(Notice& out) {
  if (!Storage.exists(PATH)) return false;
  HalFile file;
  if (!Storage.openFileForRead("UPD", PATH, file)) return false;
  // The file is a few dozen bytes: a stack buffer, no heap.
  char text[MAX_FILE_BYTES + 1];
  const size_t size = file.fileSize();
  const int read = size <= MAX_FILE_BYTES ? file.read(text, size) : -1;
  file.close();
  if (read < 0 || static_cast<size_t>(read) != size || !parse(text, size, out)) {
    LOG_ERR("UPD", "Update notice: %s is unreadable; ignoring it", PATH);
    return false;
  }
  return true;
}

bool markShown(const Notice& notice) {
  Notice shown = notice;
  shown.dismissed = true;
  return save(shown);
}

void checkQuietly() {
  LOG_INF("UPD", "Update check starting (free=%u maxAlloc=%u)", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
  // OtaUpdater holds a few strings and its HTTP client lives only inside checkForUpdate().
  OtaUpdater updater;
  const OtaUpdater::OtaUpdaterError result = updater.checkForUpdate();
  if (result != OtaUpdater::OK && result != OtaUpdater::NO_UPDATE) {
    LOG_INF("UPD", "Update check failed (%d); the notice stays as it was", static_cast<int>(result));
    return;
  }

  Notice stored;
  const bool hasStored = load(stored);
  Notice next;
  // A release without a firmware for this device (NO_UPDATE) is nothing to offer.
  const char* latest = result == OtaUpdater::OK ? updater.getLatestVersion().c_str() : nullptr;
  if (!afterCheck(hasStored ? &stored : nullptr, latest, AppVersion::version(), next)) {
    LOG_INF("UPD", "Update check: no newer release (latest=%s, running=%s)",
            updater.getLatestVersion().empty() ? "none" : updater.getLatestVersion().c_str(), AppVersion::version());
    clear();
    return;
  }
  if (hasStored && stored.tag == next.tag && stored.dismissed == next.dismissed) {
    LOG_INF("UPD", "Update check: %s already noted (shown=%d)", next.tag.c_str(), next.dismissed ? 1 : 0);
    return;
  }
  if (save(next)) {
    LOG_INF("UPD", "Update check: build %s available (%s, shown=%d)", buildLabel(next).c_str(), next.tag.c_str(),
            next.dismissed ? 1 : 0);
  }
}

}  // namespace UpdateNotice

#endif  // CROSSINK_APP_SLEEP_UPDATE_CHECK
