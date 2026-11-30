#pragma once

#include <cstdint>
#include <string>

// ESP.restart() with an RTC_NOINIT flag that survives the reboot, so setup()
// skips the boot splash and routes straight to a destination. Used to clear
// heap fragmentation accumulated during a wifi session.
// False means the restart was suppressed or a checked storage flush failed;
// the caller must remain usable. No destination token is armed on failure.

enum class NetworkBootTarget : uint32_t {
  OTA = 2,
  OPDS = 3,
  KOREADER_SYNC = 4,
  KOREADER_AUTH = 5,
  FILE_TRANSFER = 6,
  MANAGE_FONTS = 7,
  DOWNLOAD_ASSETS = 8,
  PLUGINS = 9,
  // This fork's targets start at 32 so that upstream's next targets (10, 11, ...)
  // never take their numbers. A target only lives in RTC memory across one
  // restart, never on the SD card, so the numbers can move between versions.
  BOOKORBIT_SYNC = 32,
  // The BookOrbit sync that runs behind the sleep screen before deep sleep (see
  // enterDeepSleep()). Its payload holds the BOOKORBIT_SLEEP_SYNC_PAYLOAD_* bits.
  BOOKORBIT_SLEEP_SYNC = 33,
  // A BookOrbit catalog download, restarted into so its TLS session gets a heap that
  // browsing has not fragmented. What to fetch, and the listing to return to, wait
  // on the SD card (BookOrbitCatalogListCache::saveDownloadResume()).
  BOOKORBIT_DOWNLOAD = 34,
  // The BookOrbit catalog itself on the X3 and X4, as OPDS has its own boot: every
  // listing it loads is a TLS session that needs a 16 KB record buffer in one block,
  // which the rest of the app's heap no longer has after a few pages (issue #96).
  BOOKORBIT_CATALOG = 35,
  // The BookOrbit Home's own sync: replaces its snapshot, then restarts to Home.
  BOOKORBIT_HOME_REFRESH = 36,
  // BookOrbit Sync > Home, refreshing the collections and SmartScopes its shelves are
  // picked from before it shows them.
  BOOKORBIT_HOME_SHELVES = 37,
};

// BOOKORBIT_SYNC payload: bit 16 set means bits 0-15 carry the paragraph index of the
// position being synced. The rest of the position survives the reboot as saved progress
// on the SD card; the paragraph anchor exists only in reader RAM, so it rides here.
constexpr uint32_t BOOKORBIT_SYNC_PAYLOAD_HAS_PARAGRAPH = 1u << 16;
// Bits 17-19 carry the reader's on-screen orientation plus one (0 = no reader
// override). A per-book orientation lives in SETTINGS only while the reader is open
// and its teardown restores the global value, so without this the sync screens would
// come back from the minimal network reboot in the global orientation.
// (Mirrors the KOReader sync orientation payload.)
constexpr uint32_t BOOKORBIT_SYNC_PAYLOAD_ORIENTATION_SHIFT = 17u;
constexpr uint32_t BOOKORBIT_SYNC_PAYLOAD_ORIENTATION_MASK = 0x7u << BOOKORBIT_SYNC_PAYLOAD_ORIENTATION_SHIFT;
// BOOKORBIT_SLEEP_SYNC payload: Power was still held when the device went to sleep (a
// long-press sleep), so that press belongs to the sleep gesture and must be released
// before a press can wake the device out of the sync.
constexpr uint32_t BOOKORBIT_SLEEP_SYNC_PAYLOAD_POWER_HELD = 1u << 0;
// BOOKORBIT_SLEEP_SYNC payload: the sleep screen is the Quick Resume frame, which the sync
// displays again from the saved file rather than drawing it (see SleepScreenPass).
constexpr uint32_t BOOKORBIT_SLEEP_SYNC_PAYLOAD_QUICK_RESUME = 1u << 1;
// BOOKORBIT_SLEEP_SYNC payload: the Library index matched the card when the device went to
// sleep. The restart drops that knowledge, which upstream otherwise carries from sleep to
// wake (see library::ScanSleepToken), so the sleep sync hands it over to its own sleep.
constexpr uint32_t BOOKORBIT_SLEEP_SYNC_PAYLOAD_LIBRARY_CURRENT = 1u << 2;
// BOOKORBIT_HOME_REFRESH payload: the same for the Home tile's sync, whose device scan
// would otherwise rebuild a Library index that still matches the card.
constexpr uint32_t BOOKORBIT_HOME_REFRESH_PAYLOAD_LIBRARY_CURRENT = 1u << 0;

// OTA payload: the update popup's Download (UpdateNoticeActivity). The press was the
// confirmation, so OtaUpdateActivity installs a newer release without asking again.
constexpr uint32_t OTA_PAYLOAD_INSTALL = 1u << 0;

// Every target's payload: bits 24-27 carry the Home menu entry to return to
// (ActivityManager::setHomeMenuReturn(), HomeMenuItem as a number, 0 for none), so Back still
// lands on the Home menu after the restarts the catalog, Plugins and the network screens make
// on the way in or out. Above every target's own bits; setup() strips them before routing.
constexpr uint32_t SILENT_RESTART_HOME_MENU_SHIFT = 24u;
constexpr uint32_t SILENT_RESTART_HOME_MENU_MASK = 0xFu << SILENT_RESTART_HOME_MENU_SHIFT;

constexpr bool isNetworkBootTargetValue(const uint32_t value) {
  switch (static_cast<NetworkBootTarget>(value)) {
    case NetworkBootTarget::OTA:
    case NetworkBootTarget::OPDS:
    case NetworkBootTarget::KOREADER_SYNC:
    case NetworkBootTarget::KOREADER_AUTH:
    case NetworkBootTarget::FILE_TRANSFER:
    case NetworkBootTarget::MANAGE_FONTS:
    case NetworkBootTarget::DOWNLOAD_ASSETS:
    case NetworkBootTarget::PLUGINS:
    case NetworkBootTarget::BOOKORBIT_SYNC:
    case NetworkBootTarget::BOOKORBIT_SLEEP_SYNC:
    case NetworkBootTarget::BOOKORBIT_DOWNLOAD:
    case NetworkBootTarget::BOOKORBIT_CATALOG:
    case NetworkBootTarget::BOOKORBIT_HOME_REFRESH:
    case NetworkBootTarget::BOOKORBIT_HOME_SHELVES:
      return true;
  }
  return false;
}

static_assert(isNetworkBootTargetValue(static_cast<uint32_t>(NetworkBootTarget::OTA)) &&
                  isNetworkBootTargetValue(static_cast<uint32_t>(NetworkBootTarget::OPDS)) &&
                  isNetworkBootTargetValue(static_cast<uint32_t>(NetworkBootTarget::KOREADER_SYNC)) &&
                  isNetworkBootTargetValue(static_cast<uint32_t>(NetworkBootTarget::KOREADER_AUTH)) &&
                  isNetworkBootTargetValue(static_cast<uint32_t>(NetworkBootTarget::FILE_TRANSFER)) &&
                  isNetworkBootTargetValue(static_cast<uint32_t>(NetworkBootTarget::MANAGE_FONTS)) &&
                  isNetworkBootTargetValue(static_cast<uint32_t>(NetworkBootTarget::DOWNLOAD_ASSETS)) &&
                  isNetworkBootTargetValue(static_cast<uint32_t>(NetworkBootTarget::PLUGINS)) &&
                  isNetworkBootTargetValue(static_cast<uint32_t>(NetworkBootTarget::BOOKORBIT_SYNC)) &&
                  isNetworkBootTargetValue(static_cast<uint32_t>(NetworkBootTarget::BOOKORBIT_SLEEP_SYNC)) &&
                  isNetworkBootTargetValue(static_cast<uint32_t>(NetworkBootTarget::BOOKORBIT_DOWNLOAD)) &&
                  isNetworkBootTargetValue(static_cast<uint32_t>(NetworkBootTarget::BOOKORBIT_CATALOG)) &&
                  isNetworkBootTargetValue(static_cast<uint32_t>(NetworkBootTarget::BOOKORBIT_HOME_REFRESH)) &&
                  isNetworkBootTargetValue(static_cast<uint32_t>(NetworkBootTarget::BOOKORBIT_HOME_SHELVES)),
              "Every network boot target must pass RTC target validation");

bool silentRestart();                                            // home screen
bool silentRestartToReader(bool cleanImageBaseOnEntry = false);  // currently-open EPUB (APP_STATE.openEpubPath)
// Reboots immediately after an activity releases exclusive raw storage.
bool restartToHomeAfterStorageHandoff();
bool silentRestartToNetwork(NetworkBootTarget target, uint32_t payload = 0);
bool silentRestartToManageFonts();

// The sleep sync (NetworkBootTarget::BOOKORBIT_SLEEP_SYNC) runs while the device looks
// asleep, so Power is its only input: the press that would wake the device.
bool sleepSyncWakeRequested();
// Abandons the sleep sync for that press and boots the way a power-button wake would.
void wakeFromSleepSync();
// Ends the sleep sync by entering the deep sleep it postponed (or waking, if Power
// was pressed meanwhile). The sleep screen is still on the panel and is left as is.
void completeSleepAfterSleepSync();

void armSilentRestartReaderPageBuild(const std::string& bookPath, uint16_t spineIndex, uint16_t targetPage,
                                     bool autoPageTurnActive);
bool consumeSilentRestartReaderPageBuild(const std::string& bookPath, uint16_t& spineIndex, uint16_t& targetPage,
                                         bool& autoPageTurnActive);
