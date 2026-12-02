#include <Arduino.h>
#include <BoardConfig.h>
#include <CrossInkHalFrontlight.h>
#include <FilePublication.h>
#include <FontCacheManager.h>
#include <FontDecompressor.h>
#include <FreeInkUIGfxRenderer.h>
#include <FreeInkUIIcon.h>
#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <HalClock.h>
#include <HalDisplay.h>
#include <HalGPIO.h>
#include <HalPowerManager.h>
#include <HalScalableFont.h>
#include <HalScreenCalibration.h>
#include <HalStorage.h>
#include <HalSystem.h>
#include <HalTiltSensor.h>
#include <I18n.h>
#include <LibraryBuilder.h>
#include <LibraryScanSleepToken.h>
#include <Logging.h>
#include <Memory.h>
#include <SPI.h>
#include <TrustedTime.h>

#include <cstdlib>

#include "sync/ProgressBookIterator.h"
#include "util/PluginEvents.h"
#if !defined(SIMULATOR) && !FREEINK_MCU_C3
#include <XteinkDetect.h>
#endif
#include <WallClock.h>
#include <builtinFonts/all.h>
#include <uzlib.h>

#include "AppCapabilities.h"
#if FREEINK_DEVICE_PICCO
#include "util/SlideSwitchToggle.h"
#include "util/UsbSleepWakeToken.h"
#endif

#ifdef SIMULATOR
using esp_reset_reason_t = int;
using esp_sleep_wakeup_cause_t = int;
enum : int {
  ESP_RST_UNKNOWN = 0,
  ESP_RST_POWERON,
  ESP_RST_EXT,
  ESP_RST_SW,
  ESP_RST_PANIC,
  ESP_RST_INT_WDT,
  ESP_RST_TASK_WDT,
  ESP_RST_WDT,
  ESP_RST_DEEPSLEEP,
  ESP_RST_BROWNOUT,
  ESP_RST_SDIO,
  ESP_RST_USB,
  ESP_RST_JTAG,
  ESP_RST_EFUSE,
  ESP_RST_PWR_GLITCH,
  ESP_RST_CPU_LOCKUP
};
enum : int {
  ESP_SLEEP_WAKEUP_UNDEFINED = 0,
  ESP_SLEEP_WAKEUP_ALL,
  ESP_SLEEP_WAKEUP_EXT0,
  ESP_SLEEP_WAKEUP_EXT1,
  ESP_SLEEP_WAKEUP_TIMER,
  ESP_SLEEP_WAKEUP_TOUCHPAD,
  ESP_SLEEP_WAKEUP_ULP,
  ESP_SLEEP_WAKEUP_GPIO,
  ESP_SLEEP_WAKEUP_UART,
  ESP_SLEEP_WAKEUP_WIFI,
  ESP_SLEEP_WAKEUP_COCPU,
  ESP_SLEEP_WAKEUP_COCPU_TRAP_TRIG,
  ESP_SLEEP_WAKEUP_BT
};
inline esp_reset_reason_t esp_reset_reason() { return ESP_RST_UNKNOWN; }
inline esp_sleep_wakeup_cause_t esp_sleep_get_wakeup_cause() { return ESP_SLEEP_WAKEUP_UNDEFINED; }
#else
#include <esp_sleep.h>
#include <esp_system.h>
#endif

#include <algorithm>
#include <array>
#include <cstring>
#include <string>

#ifndef SIMULATOR
#include <nvs.h>
#ifndef SIMULATOR
#include <esp_rtc_time.h>
#endif
#endif

#include "AppVersion.h"
#include "BookOrbitCredentialStore.h"
#include "BootRoute.h"
#include "CrossPointSettings.h"
#include "CrossPointState.h"
#include "DeviceCapabilities.h"
#include "DevicePinStore.h"
#include "FilenameFontSystem.h"
#include "GlobalActions.h"
#include "HyphenationPackStore.h"
#include "KOReaderCredentialStore.h"
#include "MappedInputManager.h"
#include "OpdsServerStore.h"
#include "RecentBooksStore.h"
#include "SdCardFontSystem.h"
#include "SilentRestart.h"
#include "WifiCredentialStore.h"
#include "activities/Activity.h"
#include "activities/ActivityManager.h"
#include "activities/boot_sleep/ImageFolderIndex.h"
#include "activities/boot_sleep/SleepActivity.h"
#include "activities/home/BookActions.h"
#include "activities/network/BookOrbitHomeRefreshActivity.h"
#include "activities/reader/EpubReaderUtils.h"
#include "activities/reader/KOReaderSyncActivity.h"
#include "activities/reader/ReaderUtils.h"
#include "activities/reader/ReadingStatsUtils.h"
#include "activities/reader/StatsBackup.h"
#include "activities/reader/bookorbit/BookOrbitSyncActivity.h"
#include "activities/settings/AssetDownloadActivity.h"
#include "activities/settings/BookOrbitSettingsActivity.h"
#include "activities/settings/DevicePinActivity.h"
#include "activities/settings/FontDownloadActivity.h"
#include "activities/settings/KOReaderAuthActivity.h"
#include "activities/settings/KOReaderSettingsActivity.h"
#include "activities/settings/OtaUpdateActivity.h"
#include "activities/settings/SdFirmwareUpdateActivity.h"
#include "components/UITheme.h"
#include "components/icons/tablerFilledIcons.h"
#include "fontIds.h"
#include "network/HomeWifi.h"
#include "network/UsbSerialFileTransfer.h"
#include "platform/UsbSerialJtagHandoff.h"
#include "util/BatteryUsage.h"
#if CROSSINK_APP_INSTANT_WAKE
#include "platform/LightSleep.h"
#include "util/InstantWakePolicy.h"
#endif
#include "util/PluginBundle.h"
#ifdef SIMULATOR
#include <SimulatorLifecycle.h>

#include "simulator/SimulatorHomeKeyInput.h"
#include "simulator/SimulatorSmokeTest.h"
#endif
#include "util/BatteryDiagnosticLog.h"
#include "util/BookUpdateMigration.h"
#include "util/ButtonNavigator.h"
#include "util/ButtonShortcutController.h"
#include "util/Dictionary.h"
#include "util/DictionaryRegistry.h"
#include "util/FrontlightSchedule.h"
#include "util/PowerButtonWakeWatcher.h"
#include "util/ScreenshotUtil.h"
#include "util/SleepWakePolicy.h"

GfxRenderer renderer(display);
MappedInputManager mappedInputManager(gpio, renderer);
ActivityManager activityManager(renderer, mappedInputManager);
FontDecompressor fontDecompressor;
SdCardFontSystem sdFontSystem;
DictionaryRegistry dictionaryRegistry;
FontCacheManager fontCacheManager(renderer.getFontMap(), renderer.getSdCardFonts());
static unsigned long allowSleepAt = 0;
static ButtonShortcutController buttonShortcutController;
static unsigned long lastX4ProHomeKeyTapAt = 0;
static bool x4ProHomeKeyTapPending = false;
// A held power button can span deep-sleep wake and the first main-loop frame.
// Do not treat that wake gesture as an in-session shortcut until it has been released.
static bool powerButtonReleasedSinceWake = false;
// Wake can continue once its hold has been verified. Swallow the release that
// ends that wake gesture so it cannot become an in-session button action.
static bool wakePowerReleasePending = false;

namespace {
constexpr unsigned long X4PRO_HOME_KEY_DOUBLE_TAP_MS = 300;

struct QuickLockBadgeBackdrop {
  static constexpr int SIZE = 40;
  // A 40 px square can straddle at most six 1-bit framebuffer bytes per row.
  static constexpr size_t MAX_BYTES = 6 * SIZE;

  std::array<uint8_t, MAX_BYTES> pixels{};
  int x = 0;
  int y = 0;
  size_t size = 0;
  GfxRenderer::Orientation orientation = GfxRenderer::Portrait;
  bool valid = false;

  void save(GfxRenderer& renderer, const int savedX, const int savedY) {
    x = savedX;
    y = savedY;
    orientation = renderer.getOrientation();
    size = renderer.getRegionByteSize(x, y, SIZE, SIZE);
    valid = size > 0 && size <= pixels.size() && renderer.copyRegionToBuffer(x, y, SIZE, SIZE, pixels.data(), size);
  }

  bool restore(GfxRenderer& renderer) {
    if (!valid || renderer.getOrientation() != orientation) return false;
    valid = false;
    return renderer.copyBufferToRegion(x, y, SIZE, SIZE, pixels.data(), size);
  }
};

QuickLockBadgeBackdrop quickLockBadgeBackdrop;
}  // namespace

static void logBootHeap(const char* stage) {
  LOG_DBG("BOOTMEM", "%s: free=%u maxAlloc=%u", stage, ESP.getFreeHeap(), ESP.getMaxAllocHeap());
}

// Fonts
#if !CROSSINK_SCALABLE_FONTS
EpdFont lexenddeca10RegularFont(&lexenddeca_10_regular);
EpdFont lexenddeca10BoldFont(&lexenddeca_10_bold);
EpdFont lexenddeca10ItalicFont(&lexenddeca_10_italic);
EpdFont lexenddeca10BoldItalicFont(&lexenddeca_10_bolditalic);
EpdFontFamily lexenddeca10FontFamily(&lexenddeca10RegularFont, &lexenddeca10BoldFont, &lexenddeca10ItalicFont,
                                     &lexenddeca10BoldItalicFont);
EpdFont lexenddeca12RegularFont(&lexenddeca_12_regular);
EpdFont lexenddeca12BoldFont(&lexenddeca_12_bold);
EpdFont lexenddeca12ItalicFont(&lexenddeca_12_italic);
EpdFont lexenddeca12BoldItalicFont(&lexenddeca_12_bolditalic);
EpdFontFamily lexenddeca12FontFamily(&lexenddeca12RegularFont, &lexenddeca12BoldFont, &lexenddeca12ItalicFont,
                                     &lexenddeca12BoldItalicFont);
EpdFont lexenddeca14RegularFont(&lexenddeca_14_regular);
EpdFont lexenddeca14BoldFont(&lexenddeca_14_bold);
EpdFont lexenddeca14ItalicFont(&lexenddeca_14_italic);
EpdFont lexenddeca14BoldItalicFont(&lexenddeca_14_bolditalic);
EpdFontFamily lexenddeca14FontFamily(&lexenddeca14RegularFont, &lexenddeca14BoldFont, &lexenddeca14ItalicFont,
                                     &lexenddeca14BoldItalicFont);
EpdFont lexenddeca16RegularFont(&lexenddeca_16_regular);
EpdFont lexenddeca16BoldFont(&lexenddeca_16_bold);
EpdFont lexenddeca16ItalicFont(&lexenddeca_16_italic);
EpdFont lexenddeca16BoldItalicFont(&lexenddeca_16_bolditalic);
EpdFontFamily lexenddeca16FontFamily(&lexenddeca16RegularFont, &lexenddeca16BoldFont, &lexenddeca16ItalicFont,
                                     &lexenddeca16BoldItalicFont);
EpdFont bitter10RegularFont(&bitter_10_regular);
EpdFont bitter10BoldFont(&bitter_10_bold);
EpdFont bitter10ItalicFont(&bitter_10_italic);
EpdFont bitter10BoldItalicFont(&bitter_10_bolditalic);
EpdFontFamily bitter10FontFamily(&bitter10RegularFont, &bitter10BoldFont, &bitter10ItalicFont, &bitter10BoldItalicFont);
EpdFont bitter12RegularFont(&bitter_12_regular);
EpdFont bitter12BoldFont(&bitter_12_bold);
EpdFont bitter12ItalicFont(&bitter_12_italic);
EpdFont bitter12BoldItalicFont(&bitter_12_bolditalic);
EpdFontFamily bitter12FontFamily(&bitter12RegularFont, &bitter12BoldFont, &bitter12ItalicFont, &bitter12BoldItalicFont);
EpdFont bitter14RegularFont(&bitter_14_regular);
EpdFont bitter14BoldFont(&bitter_14_bold);
EpdFont bitter14ItalicFont(&bitter_14_italic);
EpdFont bitter14BoldItalicFont(&bitter_14_bolditalic);
EpdFontFamily bitter14FontFamily(&bitter14RegularFont, &bitter14BoldFont, &bitter14ItalicFont, &bitter14BoldItalicFont);
EpdFont bitter16RegularFont(&bitter_16_regular);
EpdFont bitter16BoldFont(&bitter_16_bold);
EpdFont bitter16ItalicFont(&bitter_16_italic);
EpdFont bitter16BoldItalicFont(&bitter_16_bolditalic);
EpdFontFamily bitter16FontFamily(&bitter16RegularFont, &bitter16BoldFont, &bitter16ItalicFont, &bitter16BoldItalicFont);

#endif
EpdFont smallFont(&inter_8_regular);
EpdFontFamily smallFontFamily(&smallFont);

const EpdFont uiSymbols10Font(&ui_symbols_10);

EpdFont ui10RegularFont(&inter_10_regular);
EpdFont ui10BoldFont(&inter_10_bold);
EpdFontFamily ui10FontFamily(&ui10RegularFont, &ui10BoldFont, nullptr, nullptr, &uiSymbols10Font);

EpdFont ui12RegularFont(&inter_12_regular);
EpdFont ui12BoldFont(&inter_12_bold);
EpdFontFamily ui12FontFamily(&ui12RegularFont, &ui12BoldFont, nullptr, nullptr, &uiSymbols10Font);

const char* resetReasonName(const esp_reset_reason_t reason) {
  switch (reason) {
    case ESP_RST_POWERON:
      return "POWERON";
    case ESP_RST_EXT:
      return "EXT";
    case ESP_RST_SW:
      return "SW";
    case ESP_RST_PANIC:
      return "PANIC";
    case ESP_RST_INT_WDT:
      return "INT_WDT";
    case ESP_RST_TASK_WDT:
      return "TASK_WDT";
    case ESP_RST_WDT:
      return "WDT";
    case ESP_RST_DEEPSLEEP:
      return "DEEPSLEEP";
    case ESP_RST_BROWNOUT:
      return "BROWNOUT";
    case ESP_RST_SDIO:
      return "SDIO";
    case ESP_RST_USB:
      return "USB";
    case ESP_RST_JTAG:
      return "JTAG";
    case ESP_RST_EFUSE:
      return "EFUSE";
    case ESP_RST_PWR_GLITCH:
      return "PWR_GLITCH";
    case ESP_RST_CPU_LOCKUP:
      return "CPU_LOCKUP";
    case ESP_RST_UNKNOWN:
    default:
      return "UNKNOWN";
  }
}

const char* wakeupCauseName(const esp_sleep_wakeup_cause_t cause) {
  switch (cause) {
    case ESP_SLEEP_WAKEUP_UNDEFINED:
      return "UNDEFINED";
    case ESP_SLEEP_WAKEUP_ALL:
      return "ALL";
    case ESP_SLEEP_WAKEUP_EXT0:
      return "EXT0";
    case ESP_SLEEP_WAKEUP_EXT1:
      return "EXT1";
    case ESP_SLEEP_WAKEUP_TIMER:
      return "TIMER";
    case ESP_SLEEP_WAKEUP_TOUCHPAD:
      return "TOUCHPAD";
    case ESP_SLEEP_WAKEUP_ULP:
      return "ULP";
    case ESP_SLEEP_WAKEUP_GPIO:
      return "GPIO";
    case ESP_SLEEP_WAKEUP_UART:
      return "UART";
    case ESP_SLEEP_WAKEUP_WIFI:
      return "WIFI";
    case ESP_SLEEP_WAKEUP_COCPU:
      return "COCPU";
    case ESP_SLEEP_WAKEUP_COCPU_TRAP_TRIG:
      return "COCPU_TRAP";
    case ESP_SLEEP_WAKEUP_BT:
      return "BT";
    default:
      return "UNKNOWN";
  }
}

const char* wakeupRouteName(const HalGPIO::WakeupReason reason) {
  switch (reason) {
    case HalGPIO::WakeupReason::PowerButton:
      return "PowerButton";
    case HalGPIO::WakeupReason::AfterFlash:
      return "AfterFlash";
    case HalGPIO::WakeupReason::AfterUSBPower:
      return "AfterUSBPower";
    case HalGPIO::WakeupReason::Other:
    default:
      return "Other";
  }
}

void logMemoryStats(const char* phase) {
#if defined(BOARD_HAS_PSRAM)
  LOG_INF("MEM", "%s: heap free=%u total=%u min=%u maxAlloc=%u psram free=%u total=%u min=%u maxAlloc=%u", phase,
          ESP.getFreeHeap(), ESP.getHeapSize(), ESP.getMinFreeHeap(), ESP.getMaxAllocHeap(), ESP.getFreePsram(),
          ESP.getPsramSize(), ESP.getMinFreePsram(), ESP.getMaxAllocPsram());
#else
  LOG_INF("MEM", "%s: heap free=%u total=%u min=%u maxAlloc=%u", phase, ESP.getFreeHeap(), ESP.getHeapSize(),
          ESP.getMinFreeHeap(), ESP.getMaxAllocHeap());
#endif
}

// Retain only a successfully reconciled Library across real deep-sleep wakes.
// Consume the pair on every boot, including resets that preserve RTC memory.
RTC_NOINIT_ATTR library::ScanSleepToken libraryScanSleepToken;

// Definitions for SilentRestart.h. RTC_NOINIT survives ESP.restart() but not power loss.
RTC_NOINIT_ATTR uint32_t silentRebootMagic;
RTC_NOINIT_ATTR uint32_t silentRebootTarget;
RTC_NOINIT_ATTR uint32_t silentRebootPayload;
RTC_NOINIT_ATTR uint32_t silentReaderPageBuildMagic;
RTC_NOINIT_ATTR uint32_t silentReaderPageBuildBookHash;
RTC_NOINIT_ATTR uint32_t silentReaderPageBuildPackedTarget;
RTC_NOINIT_ATTR uint32_t silentReaderPageBuildFlags;
#if FREEINK_DEVICE_PICCO
RTC_NOINIT_ATTR UsbSleepWakeToken piccoUsbWakeToken;
static SlideSwitchToggle piccoSlideSwitch;
#endif
constexpr uint32_t SILENT_REBOOT_MAGIC = 0xC1EAB007;
constexpr uint32_t SILENT_REBOOT_TARGET_HOME = 0;
constexpr uint32_t SILENT_REBOOT_TARGET_READER = 1;
// Common restart flags share the target word so destination payloads stay intact.
constexpr uint32_t SILENT_REBOOT_FRONTLIGHT_VALID = 1U << 31;
constexpr uint32_t SILENT_REBOOT_FRONTLIGHT_ON = 1U << 30;
constexpr uint32_t SILENT_REBOOT_READER_CLEAN_IMAGE_BASE = 1U << 0;
// Written in place of SILENT_REBOOT_MAGIC by wakeFromSleepSync(), and by an Instant Wake
// that could not resume in place: the next boot is the power-button wake the sleep sync or
// the light sleep gave way to, not a silent restart.
constexpr uint32_t SLEEP_SYNC_WAKE_MAGIC = 0xC1EAB027;
constexpr uint32_t SILENT_READER_PAGE_BUILD_MAGIC = 0xC1EAB017;
constexpr uint32_t SILENT_READER_PAGE_BUILD_AUTO_TURN = 1U << 0;
constexpr uint32_t NETWORK_RENDER_TASK_STACK_BYTES = 8192;
// FreeType's anti-aliased rasterizer reserves a 16 KiB scratch pool on its
// caller's stack. Scalable fonts are S3-only, so leave C3's constrained reader
// stack unchanged and give S3 reader renders room for their normal call frames.
constexpr uint32_t READER_RENDER_TASK_STACK_BYTES = FREEINK_MCU_S3 ? 24576 : 16384;

// How the device is coming back to life, resolved once at boot. Both resume
// flows suppress the splash and leave the panel holding its pre-boot frame; a
// plain boot shows the splash. See setup() for the resolution.
using BootResume = SleepWakePolicy::Resume;

// Latched true once enterDeepSleep() commits to sleeping, before it tears down
// the current activity. WiFi activities call silentRestart() in onExit() to
// clear heap fragmentation on the way out, but deep sleep is a full chip reset
// on wake and already clears the heap, so rebooting here would just power the
// device back up against the user's sleep gesture. Cleared only if a failed
// storage shutdown cancels sleep before peripheral power is cut.
static bool deepSleepInProgress = false;

// The boot that runs the BookOrbit sleep sync (NetworkBootTarget::BOOKORBIT_SLEEP_SYNC).
// It must end in sleep, so it never starts another sleep sync.
static bool sleepSyncBoot = false;
static PowerButtonWakeWatcher sleepSyncWakeWatcher;
// Set from BOOKORBIT_SLEEP_SYNC_PAYLOAD_QUICK_RESUME.
static bool sleepSyncAfterQuickResumeSleep = false;
#if CROSSINK_APP_SLEEP_SYNC_REPEAT
// Sync While Asleep (BookOrbitSleepSyncRepeat.h): the deep sleep that ends a sleep sync
// arms the RTC timer and leaves the next sleep sync's payload here. RTC_NOINIT survives deep
// sleep and ESP.restart() but not power loss, hence the magic. A timer wake turns it into
// the sleep sync's restart token; any other wake drops it.
constexpr uint32_t SLEEP_SYNC_REPEAT_MAGIC = 0xC1EAB037;
RTC_NOINIT_ATTR uint32_t sleepSyncRepeatMagic;
RTC_NOINIT_ATTR uint32_t sleepSyncRepeatPayload;
RTC_NOINIT_ATTR uint32_t sleepSyncRepeatSeconds;
static void armSleepSyncRepeat();
#if !defined(SIMULATOR)
static void startSleepSyncRepeatIfDue(esp_reset_reason_t resetReason, esp_sleep_wakeup_cause_t wakeupCause);
static void rearmSleepSyncRepeatAfterFalseWake();
// The repeat the sleep just ended had armed: a Power press too short to wake goes back to
// that sleep with its timer.
static bool sleepSyncRepeatWasArmed = false;
#endif
#endif
// Defined after enterDeepSleep(), which upstream's sleep-overlay test expects right after
// the Picco charge overlay (test/scripts/test_sleep_charge_overlay.py).
static void powerDownForDeepSleep(bool monochromeSleepFrame);
static bool shouldSyncBookOrbitBeforeSleep();
static void restartIntoSleepSync(bool powerHeldAtSleep, bool isQuickResumeSleep);

// What the first half of a sleep (prepareForSleep()) leaves for the second (finishSleep()),
// which Instant Wake can put off until its light sleep runs out.
struct SleepStart {
  bool powerHeldAtSleep = false;
  bool isQuickResumeSleep = false;
  bool syncBeforeSleep = false;
  bool monochromeSleepFrame = false;
};
static SleepStart prepareForSleep(bool fromTimeout);
static void finishSleep(const SleepStart& start);
static void sleepNow(bool fromTimeout);
#if CROSSINK_APP_INSTANT_WAKE
// A sleep asked for through enterDeepSleep(), run at the top of the next loop() pass.
struct DeferredSleep {
  bool pending = false;
  bool fromTimeout = false;
};
static DeferredSleep deferredSleep;
static void runInstantWakeSleep(const SleepStart& start);
#endif

static void clearSilentRestartReaderPageBuild();
static std::atomic<bool> storageTransitionAborted{false};

static void queueStorageSaveAlert() {
  LOG_ERR("MAIN", "SD save failed; automatic storage transition cancelled");
  snprintf(APP_STATE.pendingAlertTitle, sizeof(APP_STATE.pendingAlertTitle), "%s", tr(STR_SD_CARD));
  snprintf(APP_STATE.pendingAlertBody, sizeof(APP_STATE.pendingAlertBody), "%s\n%s", tr(STR_ERROR_GENERAL_FAILURE),
           tr(STR_CHECK_SERIAL_OUTPUT));
  APP_STATE.pendingAlertGoHomeOnBack.store(false, std::memory_order_relaxed);
  APP_STATE.hasPendingAlert.store(true, std::memory_order_release);
  storageTransitionAborted.store(true, std::memory_order_relaxed);
}

static bool syncStorageBeforeTransition() {
#ifdef SIMULATOR
  // The simulator uses its own POSIX HAL, without the SDK volume API. Keep a
  // fault-injection seam to exercise transition cancellation on the real UI.
  const char* failure = std::getenv("CROSSINK_FAIL_STORAGE_SYNC");
  return !failure || strcmp(failure, "1") != 0;
#else
  return !Storage.ready() || Storage.syncFilesystem();
#endif
}

static bool restartWithSilentToken(const uint32_t target, const uint32_t payload, const bool restoreUsbSerial = false) {
  if (deepSleepInProgress) return false;
  std::optional<RenderLock> lock;
  if (!RenderLock::heldByCurrentTask()) lock.emplace();
  if (target == static_cast<uint32_t>(NetworkBootTarget::KOREADER_SYNC)) renderer.clearScreen();
  GUI.drawPopup(renderer, tr(STR_LOADING));
  delay(50);
  // The last popup can read SD fonts. Flush after it, while rendering is
  // quiescent; a successfully detached USB volume must never be reopened here.
  if (!syncStorageBeforeTransition()) {
    silentRebootMagic = 0;
    silentRebootTarget = 0;
    silentRebootPayload = 0;
    clearSilentRestartReaderPageBuild();
    queueStorageSaveAlert();
    return false;
  }
#ifdef SIMULATOR
  if (isNetworkBootTargetValue(target) && simulatorInterceptNetworkRestart(target, payload)) return true;
#endif
  silentRebootTarget = target | SILENT_REBOOT_FRONTLIGHT_VALID;
  if (Frontlight.isOn()) silentRebootTarget |= SILENT_REBOOT_FRONTLIGHT_ON;
  // The simulator's intercepted network boots above stay in this process, entry and all.
  silentRebootPayload = (payload & ~SILENT_RESTART_HOME_MENU_MASK) |
                        (static_cast<uint32_t>(activityManager.homeMenuReturnItem()) << SILENT_RESTART_HOME_MENU_SHIFT);
  silentRebootMagic = SILENT_REBOOT_MAGIC;
#ifdef SIMULATOR
  SimulatorLifecycle::setSilentRebootToken(silentRebootMagic, silentRebootTarget, silentRebootPayload);
#endif
  if (restoreUsbSerial) handoffUsbOtgToSerialJtag();
  ESP.restart();
  return true;
}

static uint32_t silentRestartBookHash(const std::string& bookPath) {
  return uzlib_crc32(bookPath.data(), static_cast<unsigned int>(bookPath.size()), 0);
}

static void clearSilentRestartReaderPageBuild() {
  silentReaderPageBuildMagic = 0;
  silentReaderPageBuildBookHash = 0;
  silentReaderPageBuildPackedTarget = 0;
  silentReaderPageBuildFlags = 0;
}

static bool silentRestartToHome(const uint32_t payload, const char* const description,
                                const bool restoreUsbSerial = false) {
  if (deepSleepInProgress) return false;
  clearSilentRestartReaderPageBuild();
  LOG_DBG("MAIN", "Silent restart (%s)", description);
  return restartWithSilentToken(SILENT_REBOOT_TARGET_HOME, payload, restoreUsbSerial);
}

bool silentRestart() { return silentRestartToHome(0, "target=home"); }

bool restartToHomeAfterStorageHandoff() { return silentRestartToHome(0, "target=home after storage handoff", true); }

void armSilentRestartReaderPageBuild(const std::string& bookPath, const uint16_t spineIndex, const uint16_t targetPage,
                                     const bool autoPageTurnActive) {
  silentReaderPageBuildBookHash = silentRestartBookHash(bookPath);
  silentReaderPageBuildPackedTarget = (static_cast<uint32_t>(spineIndex) << 16) | targetPage;
  silentReaderPageBuildFlags = autoPageTurnActive ? SILENT_READER_PAGE_BUILD_AUTO_TURN : 0;
  silentReaderPageBuildMagic = SILENT_READER_PAGE_BUILD_MAGIC;
}

bool consumeSilentRestartReaderPageBuild(const std::string& bookPath, uint16_t& spineIndex, uint16_t& targetPage,
                                         bool& autoPageTurnActive) {
  const bool matches = silentReaderPageBuildMagic == SILENT_READER_PAGE_BUILD_MAGIC &&
                       silentReaderPageBuildBookHash == silentRestartBookHash(bookPath);
  const uint32_t packedTarget = silentReaderPageBuildPackedTarget;
  const uint32_t flags = silentReaderPageBuildFlags;
  clearSilentRestartReaderPageBuild();
  if (!matches) {
    autoPageTurnActive = false;
    return false;
  }

  spineIndex = static_cast<uint16_t>(packedTarget >> 16);
  targetPage = static_cast<uint16_t>(packedTarget & 0xFFFFU);
  autoPageTurnActive = (flags & SILENT_READER_PAGE_BUILD_AUTO_TURN) != 0;
  return true;
}

bool silentRestartToReader(const bool cleanImageBaseOnEntry) {
  LOG_DBG("MAIN", "Silent restart (target=reader cleanImageBase=%d)", cleanImageBaseOnEntry ? 1 : 0);
  return restartWithSilentToken(SILENT_REBOOT_TARGET_READER,
                                cleanImageBaseOnEntry ? SILENT_REBOOT_READER_CLEAN_IMAGE_BASE : 0);
}

bool silentRestartToNetwork(const NetworkBootTarget target, const uint32_t payload) {
  if (deepSleepInProgress) return false;
  clearSilentRestartReaderPageBuild();
  uint32_t bootPayload = payload;
  if (target == NetworkBootTarget::BOOKORBIT_HOME_REFRESH && !library::libraryIndexNeedsRefresh()) {
    bootPayload |= BOOKORBIT_HOME_REFRESH_PAYLOAD_LIBRARY_CURRENT;
  }
  LOG_DBG("MAIN", "Silent restart (target=network/%lu payload=%lu)", static_cast<unsigned long>(target),
          static_cast<unsigned long>(bootPayload));
  return restartWithSilentToken(static_cast<uint32_t>(target), bootPayload);
}

bool silentRestartToManageFonts() { return silentRestartToNetwork(NetworkBootTarget::MANAGE_FONTS); }

static uint32_t encodeKOReaderSyncOrientation(const uint8_t orientation) {
  return orientation < CrossPointSettings::ORIENTATION_COUNT ? static_cast<uint32_t>(orientation) + 1 : 0;
}

static uint8_t decodeKOReaderSyncOrientation(const uint32_t payload) {
  return payload > 0 && payload <= CrossPointSettings::ORIENTATION_COUNT ? static_cast<uint8_t>(payload - 1)
                                                                         : CrossPointSettings::ORIENTATION_COUNT;
}

bool isGlobalPowerButtonAction(const CrossPointSettings::SHORT_PWRBTN action) {
  return isPowerButtonActionAvailableOutsideReader(action);
}

bool startGlobalSyncProgress(const bool networkBootReady, const uint8_t readerOrientation) {
#if !CROSSINK_APP_CAP_KOREADER_SYNC
  // No KOReader sync screens in this build: every caller treats false as
  // "nothing to launch", which is what an unassignable action should do.
  (void)networkBootReady;
  (void)readerOrientation;
  return false;
#else
  if (activityManager.hasActivityNamed(KOReaderSyncActivity::NAME)) {
    LOG_DBG("MAIN", "Ignoring KOReader sync shortcut while sync is already active");
    return true;
  }

  if (!KOREADER_STORE.hasCredentials()) {
    if (networkBootReady) return false;
    activityManager.pushActivity(std::make_unique<KOReaderSettingsActivity>(renderer, mappedInputManager));
    return true;
  }

  std::string epubPath = APP_STATE.openEpubPath;
  if (epubPath.empty() || !FsHelpers::hasEpubExtension(epubPath) || !Storage.exists(epubPath.c_str())) {
    if (networkBootReady) return false;
    LOG_DBG("MAIN", "No syncable EPUB open, opening KOReader settings instead");
    activityManager.pushActivity(std::make_unique<KOReaderSettingsActivity>(renderer, mappedInputManager));
    return true;
  }

  if (!networkBootReady) {
    return silentRestartToNetwork(NetworkBootTarget::KOREADER_SYNC, encodeKOReaderSyncOrientation(readerOrientation));
  }

  const DocumentMatchMethod matchMethod = KOREADER_STORE.getMatchMethod();
  auto syncActivity = makeUniqueNoThrow<KOReaderSyncActivity>(renderer, mappedInputManager, std::move(epubPath),
                                                              matchMethod, readerOrientation);
  if (!syncActivity) {
    LOG_ERR("MAIN", "OOM: KOReader sync activity (free=%u maxAlloc=%u)", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    return false;
  }
  activityManager.replaceActivity(std::move(syncActivity));
  return true;
#endif
}

// Mirrors startGlobalSyncProgress() for the BookOrbit provider (kept separate, like the
// sync activities themselves, so BookOrbit support cannot regress the KOReader path).
// networkBootReady mirrors the KOReader flow: false is a live request, which restarts
// into a minimal network boot like KOReader does; true is the resume after that
// restart. The payload is the BOOKORBIT_SYNC restart payload. sleepSync starts the
// sync that runs behind the sleep screen; it always comes from its own network boot.
bool startGlobalBookOrbitSync(const bool networkBootReady, const uint32_t payload, const bool sleepSync) {
  if (!BOOKORBIT_STORE.hasCredentials()) {
    if (networkBootReady) return false;
    activityManager.pushActivity(std::make_unique<BookOrbitSettingsActivity>(renderer, mappedInputManager));
    return true;
  }

  const std::string epubPath = APP_STATE.openEpubPath;
  if (epubPath.empty() || !FsHelpers::hasEpubExtension(epubPath) || !Storage.exists(epubPath.c_str())) {
    if (sleepSync) {
      // No book open: the sleep sync still brings the recent books and the Home up to date.
      auto syncActivity = makeUniqueNoThrow<BookOrbitSyncActivity>(renderer, mappedInputManager, std::string(), 0, 0, 1,
                                                                   KOReaderPosition{}, std::string(), std::nullopt,
                                                                   true, CrossPointSettings::ORIENTATION_COUNT, true);
      if (!syncActivity) {
        LOG_ERR("MAIN", "OOM: BookOrbit sleep sync (free=%u maxAlloc=%u)", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
        return false;
      }
      activityManager.replaceActivity(std::move(syncActivity));
      return true;
    }
    if (networkBootReady) return false;
    LOG_DBG("MAIN", "No syncable EPUB open, opening BookOrbit settings instead");
    activityManager.pushActivity(std::make_unique<BookOrbitSettingsActivity>(renderer, mappedInputManager));
    return true;
  }

  // Restart before loading anything: the epub load below would only be thrown away, and
  // BookOrbitSyncActivity::onEnter() would order this same restart anyway. The position
  // comes from saved progress here, so the restart payload carries no paragraph anchor.
  if (!networkBootReady) {
    silentRestartToNetwork(NetworkBootTarget::BOOKORBIT_SYNC);
    return true;
  }

  // A catalog update this book has not finished (see ReaderActivity::loadEpub): the sync must
  // see the state under the new copy's hash, and no highlight whose chapter changed.
  if (BookUpdateMigration::pending(epubPath)) BookUpdateMigration::begin(epubPath, /*renderCacheIsOld=*/false);
  auto epub = std::make_shared<Epub>(epubPath, "/.crosspoint");
  if (!epub->load(true, SETTINGS.embeddedStyle == 0)) {
    LOG_ERR("MAIN", "Failed to load EPUB for global BookOrbit sync: %s", epubPath.c_str());
    if (sleepSync) return false;
    activityManager.pushActivity(std::make_unique<BookOrbitSettingsActivity>(renderer, mappedInputManager));
    return true;
  }
  BookUpdateMigration::finish(*epub);

  epub->setupCacheDir();

  int spineIndex = 0;
  int pageNumber = 0;
  int totalPagesInSpine = 1;
  EpubReaderUtils::Progress progress;
  if (EpubReaderUtils::loadProgress(*epub, progress, "MAIN")) {
    spineIndex = progress.spineIndex;
    pageNumber = progress.pageNumber;
    if (progress.hasPageCount) {
      totalPagesInSpine = std::max(1, progress.pageCount);
    }
  }

  if (spineIndex < 0 || spineIndex >= epub->getSpineItemsCount()) {
    spineIndex = 0;
  }

  CrossPointPosition localPos = {spineIndex, pageNumber, totalPagesInSpine};
  if (progress.hasVisibleTextOffset) {
    localPos.visibleTextOffset = progress.visibleTextOffset;
    localPos.hasVisibleTextOffset = true;
  }
  std::optional<uint16_t> paragraphIndex;
  if ((payload & BOOKORBIT_SYNC_PAYLOAD_HAS_PARAGRAPH) != 0) {
    paragraphIndex = static_cast<uint16_t>(payload & 0xFFFFu);
    localPos.paragraphIndex = *paragraphIndex;
    localPos.hasParagraphIndex = true;
  }
  KOReaderPosition localKoPos = ProgressMapper::toKOReader(epub, localPos);
  const int tocIdx = epub->getTocIndexForSpineIndex(spineIndex);
  std::string localChapterName = (tocIdx >= 0) ? epub->getTocItem(tocIdx).title : "";

  // One-based in the payload; 0 means the sync ran without a reader orientation
  // override and follows the global setting (see SilentRestart.h).
  const uint32_t orientationBits =
      (payload & BOOKORBIT_SYNC_PAYLOAD_ORIENTATION_MASK) >> BOOKORBIT_SYNC_PAYLOAD_ORIENTATION_SHIFT;
  const uint8_t readerOrientation = orientationBits > 0 && orientationBits <= CrossPointSettings::ORIENTATION_COUNT
                                        ? static_cast<uint8_t>(orientationBits - 1)
                                        : CrossPointSettings::ORIENTATION_COUNT;

  auto syncActivity = makeUniqueNoThrow<BookOrbitSyncActivity>(
      renderer, mappedInputManager, epubPath, spineIndex, pageNumber, totalPagesInSpine, std::move(localKoPos),
      std::move(localChapterName), paragraphIndex, networkBootReady, readerOrientation, sleepSync);
  if (!syncActivity) {
    LOG_ERR("MAIN", "OOM: BookOrbit sync activity (free=%u maxAlloc=%u)", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    return false;
  }
  activityManager.replaceActivity(std::move(syncActivity));
  return true;
}

CrossPointSettings::SHORT_PWRBTN getPowerButtonAction() {
  static bool longPowerButtonHandled = false;

  if (mappedInputManager.wasReleased(MappedInputManager::Button::Power)) {
    if (longPowerButtonHandled) {
      longPowerButtonHandled = false;
      return CrossPointSettings::SHORT_PWRBTN::IGNORE;
    }

    return mappedInputManager.getHeldTime() < SETTINGS.getPowerButtonLongPressDuration()
               ? static_cast<CrossPointSettings::SHORT_PWRBTN>(SETTINGS.shortPwrBtn)
               : static_cast<CrossPointSettings::SHORT_PWRBTN>(SETTINGS.longPwrBtn);
  }

  if (longPowerButtonHandled || !mappedInputManager.isPressed(MappedInputManager::Button::Power) ||
      mappedInputManager.getHeldTime() < SETTINGS.getPowerButtonLongPressDuration()) {
    return CrossPointSettings::SHORT_PWRBTN::IGNORE;
  }

  const auto action = static_cast<CrossPointSettings::SHORT_PWRBTN>(SETTINGS.longPwrBtn);
  if (!isGlobalPowerButtonAction(action)) {
    return CrossPointSettings::SHORT_PWRBTN::IGNORE;
  }

  longPowerButtonHandled = true;
  return action;
}

void notifyQuickLockChanged() {
  const bool locked = buttonShortcutController.isQuickLocked();
  x4ProHomeKeyTapPending = false;
  mappedInputManager.clearInjectedReleases();
  LOG_DBG("MAIN", "Quick Lock %s", locked ? "enabled" : "disabled");
  if (locked) {
    APP_STATE.quickLockRestoreFrontlight = Frontlight.isOn();
    Frontlight.setOn(false);
    activityManager.notifyInputLockChanged(true);
    int top = 0;
    int right = 0;
    int bottom = 0;
    int left = 0;
    renderer.getOrientedViewableTRBL(&top, &right, &bottom, &left);
    const int x = std::max(left, renderer.getScreenWidth() - right - QuickLockBadgeBackdrop::SIZE);
    const int y = std::max(top, renderer.getScreenHeight() - bottom - QuickLockBadgeBackdrop::SIZE);
    // ActivityManager applies Night Mode at the display boundary, so direct
    // framebuffer writes retain the normal palette.
    constexpr bool background = false;
    constexpr bool foreground = true;
    RenderLock lock;
    quickLockBadgeBackdrop.save(renderer, x, y);
    renderer.fillRect(x, y, QuickLockBadgeBackdrop::SIZE, QuickLockBadgeBackdrop::SIZE, background);
    freeink::ui::GfxRendererTarget target(renderer);
    const auto iconX = static_cast<int16_t>(x + (QuickLockBadgeBackdrop::SIZE - icon_tabler_lock_28.w) / 2);
    const auto iconY = static_cast<int16_t>(y + (QuickLockBadgeBackdrop::SIZE - icon_tabler_lock_28.h) / 2);
    target.bitmap(freeink::ui::Rect{iconX, iconY, static_cast<int16_t>(icon_tabler_lock_28.w),
                                    static_cast<int16_t>(icon_tabler_lock_28.h)},
                  freeink::ui::bitmapFromIcon(icon_tabler_lock_28), freeink::ui::BitmapMode::Center,
                  freeink::ui::Paint::solid(foreground ? freeink::ui::Color::Black : freeink::ui::Color::White));
    renderer.displayBuffer(HalDisplay::FAST_REFRESH);
  } else {
    bool restoredBadgeBackdrop = false;
    {
      RenderLock lock;
      restoredBadgeBackdrop = quickLockBadgeBackdrop.restore(renderer);
      if (restoredBadgeBackdrop) renderer.displayBuffer(HalDisplay::FAST_REFRESH);
    }
    if (APP_STATE.quickLockRestoreFrontlight) {
      Frontlight.setOn(true);
      APP_STATE.quickLockRestoreFrontlight = false;
    }
    if (!restoredBadgeBackdrop) (void)activityManager.requestUpdateAndWait();
    activityManager.notifyInputLockChanged(false);
  }
}

// While the Device PIN prompt is up, Power may only sleep, refresh or work the light.
static bool powerActionAllowedAtDeviceLock(const CrossPointSettings::SHORT_PWRBTN action) {
  switch (action) {
    case CrossPointSettings::SHORT_PWRBTN::SLEEP:
    case CrossPointSettings::SHORT_PWRBTN::SLEEP_ONLY:
    case CrossPointSettings::SHORT_PWRBTN::WAKE_ONLY:
    case CrossPointSettings::SHORT_PWRBTN::FORCE_REFRESH:
    case CrossPointSettings::SHORT_PWRBTN::TOGGLE_FRONTLIGHT:
      return true;
    default:
      return false;
  }
}

bool handleGlobalPowerButtonAction(const CrossPointSettings::SHORT_PWRBTN action,
                                   const QuickLockTrigger quickLockTrigger) {
  if (activityManager.isDeviceLock() && !powerActionAllowedAtDeviceLock(action)) return false;
  switch (action) {
    case CrossPointSettings::SHORT_PWRBTN::SLEEP:
    case CrossPointSettings::SHORT_PWRBTN::SLEEP_ONLY:
      enterDeepSleep();
      return true;
    case CrossPointSettings::SHORT_PWRBTN::WAKE_ONLY:
      return true;
    case CrossPointSettings::SHORT_PWRBTN::QUICK_LOCK:
      if (quickLockTrigger == QuickLockTrigger::None) {
        LOG_ERR("MAIN", "Quick Lock requested without an input trigger");
        return false;
      }
      buttonShortcutController.toggleQuickLock(mappedInputManager.buttonSampleTime(), quickLockTrigger,
                                               quickLockTrigger == QuickLockTrigger::LongPower);
      notifyQuickLockChanged();
      return true;
    case CrossPointSettings::SHORT_PWRBTN::FORCE_REFRESH: {
      // Reader redraws must replace overlays before the panel refreshes.
      if (activityManager.requestManualReaderRefresh()) {
        return true;
      }
      RenderLock lock;
      renderer.displayBuffer(manualScreenRefreshMode());
      return true;
    }
    case CrossPointSettings::SHORT_PWRBTN::SCREENSHOT: {
      if (activityManager.canSnapshotForSleepOverlay()) {
        return false;
      }
      RenderLock lock;
      ScreenshotUtil::takeScreenshot(renderer);
      return true;
    }
    case CrossPointSettings::SHORT_PWRBTN::SYNC_PROGRESS:
      if (activityManager.canSnapshotForSleepOverlay()) {
        return false;
      }
      // Also covers the reader's children (clip selection, dictionary...): the
      // reader beneath them still holds its epub and section, so pushing a sync
      // on top would bring WiFi up with far too little heap. The reader runs
      // this shortcut itself, with its release choreography, when it is current.
      if (activityManager.isReaderActivity()) {
        return false;
      }
      return startGlobalSyncProgress();
    case CrossPointSettings::SHORT_PWRBTN::BOOKORBIT_SYNC:
      if (activityManager.canSnapshotForSleepOverlay()) {
        return false;
      }
      // Same reader-children guard as SYNC_PROGRESS above.
      if (activityManager.isReaderActivity()) {
        return false;
      }
      return startGlobalBookOrbitSync();
    case CrossPointSettings::SHORT_PWRBTN::FILE_TRANSFER:
      if (activityManager.canSnapshotForSleepOverlay()) {
        return false;
      }
      activityManager.goToFileTransfer();
      return true;
    case CrossPointSettings::SHORT_PWRBTN::CALIBRE_WIRELESS:
      if (activityManager.canSnapshotForSleepOverlay()) {
        return false;
      }
      activityManager.goToCalibreWireless();
      return true;
    case CrossPointSettings::SHORT_PWRBTN::JOIN_NETWORK:
      if (activityManager.canSnapshotForSleepOverlay()) {
        return false;
      }
      activityManager.goToJoinNetworkFileTransfer();
      return true;
    case CrossPointSettings::SHORT_PWRBTN::CREATE_HOTSPOT:
      if (activityManager.canSnapshotForSleepOverlay()) {
        return false;
      }
      activityManager.goToHotspotFileTransfer();
      return true;
    case CrossPointSettings::SHORT_PWRBTN::LIBRARY:
      activityManager.goToLibrary();
      return true;
    case CrossPointSettings::SHORT_PWRBTN::TOGGLE_FRONTLIGHT: {
      if (!Frontlight.present()) return false;
      const bool lightOn = !Frontlight.isOn();
      Frontlight.setOn(lightOn);
      SETTINGS.frontlightOn = lightOn ? 1 : 0;
      activityManager.persistGlobalSettings();
      LOG_INF("LIGHT", "Frontlight toggled %s by shortcut", lightOn ? "on" : "off");
      return true;
    }
    case CrossPointSettings::SHORT_PWRBTN::TOGGLE_PAGE_TURN_GESTURES:
      if (!gpio.hasTouch()) return false;
      SETTINGS.disablePageTurnGestures = !SETTINGS.disablePageTurnGestures;
      activityManager.persistGlobalSettings();
      activityManager.requestUpdate();
      return true;
    case CrossPointSettings::SHORT_PWRBTN::TOGGLE_TOUCHSCREEN:
      if (!gpio.hasTouch()) return false;
      SETTINGS.disableReaderTouchscreen = SETTINGS.disableReaderTouchscreen ? 0 : 1;
      activityManager.persistGlobalSettings();
      LOG_INF("TOUCH", "Touchscreen %s by shortcut", SETTINGS.disableReaderTouchscreen ? "disabled" : "enabled");
      BookActions::showTouchscreenToast(renderer, activityManager.isReaderActivity(),
                                        BookActions::TouchscreenToggleSource::Button);
      activityManager.requestUpdate();
      return true;
    default:
      return false;
  }
  return false;
}

bool dispatchShortcutAction(const CrossPointSettings::SHORT_PWRBTN action) {
  if (activityManager.isDeviceLock() && !powerActionAllowedAtDeviceLock(action)) return false;
  if (action == CrossPointSettings::SHORT_PWRBTN::READING_STATS && !SETTINGS.shouldTrackReadingStats()) return false;
  // An EPUB reader may have a per-book orientation that is restored during
  // teardown. Let it hand off Sync Progress before the global restart drops
  // that transient setting.
  if (action == CrossPointSettings::SHORT_PWRBTN::SYNC_PROGRESS && activityManager.handleShortcutAction(action)) {
    return true;
  }
  return handleGlobalPowerButtonAction(action) || activityManager.handleShortcutAction(action);
}

ButtonShortcutController::ChordAction configuredChordAction() {
  const auto rawAction = SETTINGS.powerChordAction;
  if (rawAction >= CrossPointSettings::POWER_CHORD_ACTION_COUNT) {
    return ButtonShortcutController::ChordAction::Disabled;
  }
  return static_cast<ButtonShortcutController::ChordAction>(rawAction);
}

ButtonShortcutController::ChordAction configuredSideButtonChordAction() {
  const auto rawAction = SETTINGS.sideButtonChordAction;
  if (rawAction >= CrossPointSettings::POWER_CHORD_ACTION_COUNT) {
    return ButtonShortcutController::ChordAction::Disabled;
  }
  return static_cast<ButtonShortcutController::ChordAction>(rawAction);
}

CrossPointSettings::SHORT_PWRBTN chordPowerAction(const ButtonShortcutController::ChordAction action) {
  using Chord = ButtonShortcutController::ChordAction;
  using Power = CrossPointSettings::SHORT_PWRBTN;
  switch (action) {
    case Chord::Sleep:
      return Power::SLEEP;
    case Chord::PageTurn:
      return Power::PAGE_TURN;
    case Chord::PreviousPage:
      return Power::PREVIOUS_PAGE;
    case Chord::ToggleBookmark:
      return Power::TOGGLE_BOOKMARK;
    case Chord::ReadingStats:
      return Power::READING_STATS;
    case Chord::MarkFinished:
      return Power::MARK_FINISHED;
    case Chord::ForceRefresh:
      return Power::FORCE_REFRESH;
    case Chord::ToggleFont:
      return Power::TOGGLE_FONT;
    case Chord::ToggleGuideDots:
      return Power::TOGGLE_GUIDE_DOTS;
    case Chord::ToggleFocusReading:
      return Power::TOGGLE_FOCUS_READING;
    case Chord::CyclePageTurn:
      return Power::CYCLE_PAGE_TURN;
    case Chord::SyncProgress:
      return Power::SYNC_PROGRESS;
    case Chord::NearbyPositionSync:
      return Power::NEARBY_POSITION_SYNC;
    case Chord::Library:
      return Power::LIBRARY;
    case Chord::HomeReader:
      return Power::HOME_READER;
    case Chord::BackHome:
      return Power::BACK_HOME;
    case Chord::SelectChapter:
      return Power::SELECT_CHAPTER;
    case Chord::RotateFlip:
      return Power::ROTATE_FLIP;
    case Chord::BookOrbitSync:
      return Power::BOOKORBIT_SYNC;
    case Chord::FileTransfer:
      return Power::FILE_TRANSFER;
    case Chord::CalibreWireless:
      return Power::CALIBRE_WIRELESS;
    case Chord::JoinNetwork:
      return Power::JOIN_NETWORK;
    case Chord::CreateHotspot:
      return Power::CREATE_HOTSPOT;
    case Chord::ToggleDarkMode:
      return Power::TOGGLE_DARK_MODE;
    case Chord::Footnotes:
      return Power::FOOTNOTES;
    case Chord::FileBrowser:
      return Power::FILE_BROWSER;
    case Chord::CreateClipping:
      return Power::CREATE_CLIPPING;
    case Chord::LookupWord:
      return Power::LOOKUP_WORD;
    case Chord::ToggleHomeButton:
      return Power::TOGGLE_HOME_BUTTON_IN_READER;
    case Chord::QuickActions:
      return Power::QUICK_ACTIONS;
    case Chord::ToggleFrontlight:
      return Power::TOGGLE_FRONTLIGHT;
    case Chord::TogglePageTurnGestures:
      return Power::TOGGLE_PAGE_TURN_GESTURES;
    case Chord::ToggleTouchscreen:
      return Power::TOGGLE_TOUCHSCREEN;
    default:
      return Power::IGNORE;
  }
}

bool dispatchButtonShortcut(const ButtonShortcutController::Result& result) {
  switch (result.event) {
    case ButtonShortcutController::Event::None:
      return false;
    case ButtonShortcutController::Event::QuickLockChanged:
      notifyQuickLockChanged();
      return true;
    case ButtonShortcutController::Event::Screenshot: {
      RenderLock lock;
      ScreenshotUtil::takeScreenshot(renderer);
      return true;
    }
    case ButtonShortcutController::Event::PageTurn:
      mappedInputManager.injectRelease(MappedInputManager::Button::Right);
      break;
    case ButtonShortcutController::Event::ConfiguredAction:
      return dispatchShortcutAction(chordPowerAction(result.action));
    case ButtonShortcutController::Event::TouchscreenEscapeHatch:
      if (activityManager.openReaderSettingsForTouchscreenEscapeHatch()) return true;
      return deviceUsesGlobalTouchscreenLock() && SETTINGS.disableReaderTouchscreen &&
             dispatchShortcutAction(CrossPointSettings::SHORT_PWRBTN::TOGGLE_TOUCHSCREEN);
  }

  activityManager.loop();
  mappedInputManager.clearInjectedReleases();
  return true;
}

namespace {
constexpr uint8_t TILT_SLEEP_MAX_ATTEMPTS = 3;
constexpr uint16_t TILT_SLEEP_RETRY_DELAY_MS = 10;

void putTiltSensorToSleepForDeepSleep() {
  if (!halTiltSensor.isAvailable()) {
    return;
  }

  for (uint8_t attempt = 0; attempt < TILT_SLEEP_MAX_ATTEMPTS; ++attempt) {
    if (halTiltSensor.deepSleep()) {
      return;
    }
    delay(TILT_SLEEP_RETRY_DELAY_MS);
  }
  LOG_ERR("MAIN", "Tilt sensor did not confirm sleep before deep sleep");
}

bool executeX4ProHomeButtonAction(const uint8_t action,
                                  const QuickLockTrigger quickLockTrigger = QuickLockTrigger::None) {
  switch (action) {
    case CrossPointSettings::HOME_BUTTON_BACK_HOME:
      return activityManager.handleHomeButtonBackOrHome();
    case CrossPointSettings::HOME_BUTTON_TOGGLE_FRONTLIGHT: {
      const bool lightOn = !Frontlight.isOn();
      Frontlight.setOn(lightOn);
      SETTINGS.frontlightOn = lightOn ? 1 : 0;
      activityManager.persistGlobalSettings();
      LOG_INF("LIGHT", "Frontlight toggled %s by Home key", lightOn ? "on" : "off");
      return true;
    }
    case CrossPointSettings::HOME_BUTTON_READER_MENU:
      return activityManager.openReaderMenuFromShortcut();
    default:
      break;
  }

  if (action >= CrossPointSettings::SHORT_PWRBTN_COUNT) {
    return false;
  }

  const auto powerAction = static_cast<CrossPointSettings::SHORT_PWRBTN>(action);
  if (powerAction == CrossPointSettings::SHORT_PWRBTN::SYNC_PROGRESS) {
    dispatchShortcutAction(powerAction);
    return true;
  }
  if (handleGlobalPowerButtonAction(powerAction, quickLockTrigger)) {
    return true;
  }
  activityManager.handleShortcutAction(powerAction);
  return true;
}

bool wasX4ProHomeKeyTapped() {
#ifdef SIMULATOR
  return simulatorHomeKeyInput.wasTapped();
#else
  return gpio.wasHomeKeyTapped();
#endif
}

bool wasX4ProHomeKeyLongPressed() {
#ifdef SIMULATOR
  return simulatorHomeKeyInput.wasLongPressed();
#else
  return gpio.wasHomeKeyLongPressed();
#endif
}

bool unlockX4ProHomeQuickLock(const QuickLockTrigger trigger) {
  if (!buttonShortcutController.tryUnlockWithTrigger(mappedInputManager.buttonSampleTime(), trigger)) {
    return false;
  }
  notifyQuickLockChanged();
  return true;
}

bool handleX4ProHomeKeyQuickLockUnlock() {
  if (!mappedInputManager.hasHomeKey()) {
    return false;
  }

  const QuickLockTrigger trigger = buttonShortcutController.quickLockTrigger();
  if (trigger == QuickLockTrigger::HomeTap) {
    return wasX4ProHomeKeyTapped() && unlockX4ProHomeQuickLock(trigger);
  }
  if (trigger == QuickLockTrigger::HomeLongPress) {
    return wasX4ProHomeKeyLongPressed() && unlockX4ProHomeQuickLock(trigger);
  }
  if (trigger != QuickLockTrigger::HomeDoubleTap) {
    return false;
  }

  const unsigned long now = millis();
  if (x4ProHomeKeyTapPending && now - lastX4ProHomeKeyTapAt > X4PRO_HOME_KEY_DOUBLE_TAP_MS) {
    x4ProHomeKeyTapPending = false;
  }
  if (!wasX4ProHomeKeyTapped()) {
    return false;
  }
  if (!x4ProHomeKeyTapPending) {
    lastX4ProHomeKeyTapAt = now;
    x4ProHomeKeyTapPending = true;
    return true;
  }

  x4ProHomeKeyTapPending = false;
  return unlockX4ProHomeQuickLock(trigger);
}

bool handleX4ProHomeKeyShortcuts() {
  if (!mappedInputManager.hasHomeKey()) {
    return false;
  }

  // A modal owns Home too. Clear a pending single tap so a gesture started
  // while Quick Actions is open cannot fire after the popup closes.
  if (activityManager.blocksGlobalInput()) {
    const bool hadPendingTap = x4ProHomeKeyTapPending;
    x4ProHomeKeyTapPending = false;
    mappedInputManager.clearDeferredHomeGesture();
    return hadPendingTap || wasX4ProHomeKeyTapped() || wasX4ProHomeKeyLongPressed();
  }

  // Reader menus set the touchscreen override while they are active, which
  // intentionally lets Home work there. On a page, consume every Home edge
  // and discard a deferred single tap so nothing fires after it is re-enabled.
  if (mappedInputManager.isHomeButtonLockedInReader()) {
    const bool hadPendingTap = x4ProHomeKeyTapPending;
    x4ProHomeKeyTapPending = false;
    mappedInputManager.clearDeferredHomeGesture();
    return hadPendingTap || wasX4ProHomeKeyTapped() || wasX4ProHomeKeyLongPressed();
  }

  // A lower-bezel swipe can report a capacitive Home tap as well. Let the
  // screen gesture win and cancel any delayed single-tap interpretation so it
  // cannot navigate Home after the list has already handled the swipe.
  if (mappedInputManager.wasSwipe() != MappedInputManager::SwipeDir::None) {
    x4ProHomeKeyTapPending = false;
    mappedInputManager.clearDeferredHomeGesture();
    return false;
  }

  const unsigned long now = millis();
  bool completedPendingTap = false;
  if (x4ProHomeKeyTapPending && now - lastX4ProHomeKeyTapAt > X4PRO_HOME_KEY_DOUBLE_TAP_MS) {
    // A single-tap action must wait briefly so the reader does not navigate
    // away before a second capacitive-key tap can be recognized.
    x4ProHomeKeyTapPending = false;
    if (SETTINGS.homeButtonTapAction == CrossPointSettings::HOME_BUTTON_BACK_HOME) {
      // Keep reader menus and other overlays on their existing local Home route.
      mappedInputManager.queueDeferredHomeGesture();
    } else {
      executeX4ProHomeButtonAction(SETTINGS.homeButtonTapAction, QuickLockTrigger::HomeTap);
      completedPendingTap = true;
    }
  }

  if (wasX4ProHomeKeyLongPressed()) {
    // A hold is a separate gesture, not the second half of a double tap.
    x4ProHomeKeyTapPending = false;
    if (SETTINGS.homeButtonLongPressAction == CrossPointSettings::HOME_BUTTON_READER_MENU) {
      return completedPendingTap;
    }
    executeX4ProHomeButtonAction(SETTINGS.homeButtonLongPressAction, QuickLockTrigger::HomeLongPress);
    return true;
  }

  if (!wasX4ProHomeKeyTapped()) return completedPendingTap;

  if (!x4ProHomeKeyTapPending) {
    lastX4ProHomeKeyTapAt = now;
    x4ProHomeKeyTapPending = true;
    return true;
  }

  x4ProHomeKeyTapPending = false;
  executeX4ProHomeButtonAction(SETTINGS.homeButtonDoubleTapAction, QuickLockTrigger::HomeDoubleTap);
  return true;
}
}  // namespace
constexpr char SLEEP_FRAME_FILE[] = "/.crosspoint/sleep_frame.bin";

static void saveSleepFrameBuffer() {
  HalFile file;
  if (!Storage.openFileForWrite("SLP", SLEEP_FRAME_FILE, file)) return;
  file.write(renderer.getFrameBuffer(), renderer.getBufferSize());
  file.close();
}

static bool loadSleepFrameBuffer() {
  HalFile file;
  if (!Storage.openFileForRead("SLP", SLEEP_FRAME_FILE, file)) return false;
  const size_t bufferSize = display.getBufferSize();
  const size_t bytesRead = file.read(display.getFrameBuffer(), bufferSize);
  file.close();
  if (bytesRead != bufferSize) {
    Storage.remove(SLEEP_FRAME_FILE);
    return false;
  }
  Storage.remove(SLEEP_FRAME_FILE);
  return true;
}

static bool preflightSleepFrameBuffer() {
  if (!Storage.exists(SLEEP_FRAME_FILE)) return false;

  HalFile file;
  if (!Storage.openFileForRead("SLP", SLEEP_FRAME_FILE, file)) {
    LOG_ERR("SLP", "Failed to open Quick Resume frame for preflight");
    Storage.remove(SLEEP_FRAME_FILE);
    return false;
  }

#ifdef SIMULATOR
  // The simulator's legacy display stub has no X3 runtime geometry. This path
  // is unreachable there because it cannot identify a UC8279 X3 profile.
  const size_t expectedSize = HalDisplay::BUFFER_SIZE;
#else
  const size_t expectedSize = EInkDisplay::X3_BUFFER_SIZE;
#endif
  const size_t actualSize = file.fileSize();
  file.close();
  if (SleepWakePolicy::hasValidSavedFrame(true, actualSize, expectedSize)) return true;

  LOG_ERR("SLP", "Invalid Quick Resume frame: expected=%u actual=%u", static_cast<unsigned>(expectedSize),
          static_cast<unsigned>(actualSize));
  Storage.remove(SLEEP_FRAME_FILE);
  return false;
}

bool shouldClearX4WakeGhosting() {
#if FREEINK_DEVICE_X4
  return gpio.deviceIsX4();
#else
  return false;
#endif
}

// Wake validation runs before the SD card and its settings file are available.
// Mirror the one setting that changes its behavior while entering sleep, so a
// permitted short wake press can pass verification even after the button has
// been released during boot. The write is skipped when the value is unchanged.
constexpr char WAKE_NVS_NAMESPACE[] = "crosspoint";
constexpr char WAKE_SHORT_PRESS_KEY[] = "wakeShortPr";
// Mirrored alongside: whether the last sleep kept the battery latch engaged
// (SETTINGS.keepClockInSleep). A wake that fails verification must go back to
// sleep the same way it came, not power the board off and lose the clock.
constexpr char WAKE_KEEP_LATCH_KEY[] = "wakeKeepLatch";

bool readWakeShortPressFromNvs() {
#ifdef SIMULATOR
  return false;
#else
  nvs_handle_t handle;
  if (nvs_open(WAKE_NVS_NAMESPACE, NVS_READONLY, &handle) != ESP_OK) return false;
  uint8_t value = 0;
  const esp_err_t result = nvs_get_u8(handle, WAKE_SHORT_PRESS_KEY, &value);
  nvs_close(handle);
  return result == ESP_OK && value != 0;
#endif
}

bool readWakeKeepLatchFromNvs() {
#ifdef SIMULATOR
  return false;
#else
  nvs_handle_t handle;
  if (nvs_open(WAKE_NVS_NAMESPACE, NVS_READONLY, &handle) != ESP_OK) return false;
  uint8_t value = 0;
  const esp_err_t result = nvs_get_u8(handle, WAKE_KEEP_LATCH_KEY, &value);
  nvs_close(handle);
  return result == ESP_OK && value != 0;
#endif
}
void mirrorWakeShortPressToNvs() {
#ifndef SIMULATOR
  const uint8_t expected = SETTINGS.shortPowerPressWakes() ? 1 : 0;
  const uint8_t expectedKeepLatch = SETTINGS.keepClockInSleep != 0 ? 1 : 0;
  nvs_handle_t handle;
  if (nvs_open(WAKE_NVS_NAMESPACE, NVS_READWRITE, &handle) != ESP_OK) return;
  bool dirty = false;
  uint8_t current = 0;
  const bool hasCurrent = nvs_get_u8(handle, WAKE_SHORT_PRESS_KEY, &current) == ESP_OK;
  if (!hasCurrent || current != expected) {
    nvs_set_u8(handle, WAKE_SHORT_PRESS_KEY, expected);
    dirty = true;
  }
  uint8_t currentKeepLatch = 0;
  const bool hasKeepLatch = nvs_get_u8(handle, WAKE_KEEP_LATCH_KEY, &currentKeepLatch) == ESP_OK;
  if (!hasKeepLatch || currentKeepLatch != expectedKeepLatch) {
    nvs_set_u8(handle, WAKE_KEEP_LATCH_KEY, expectedKeepLatch);
    dirty = true;
  }
  if (dirty) {
    nvs_commit(handle);
  }
  nvs_close(handle);
#endif
}

#if FREEINK_DEVICE_PICCO
struct SleepChargeOverlay {
  HeapByteBuffer frame;
  Rect strip;
  bool monochrome = false;
  int paintedPercent = -1;

#if CROSSINK_BATTERY_DIAG_LOG
  static void pollChargeComplete(void* context, const HalPowerManager::ChargerStatus& status) {
    auto* overlay = static_cast<SleepChargeOverlay*>(context);
    const int percent = overlay ? overlay->paintedPercent : -1;
    BatteryDiagnosticLog::pollChargeComplete(BoardConfig::ACTIVE.name, &percent, &status);
  }
#endif

  static void draw(void* context, bool charging, uint16_t percent) {
    auto& overlay = *static_cast<SleepChargeOverlay*>(context);
    std::optional<RenderLock> lock;
    if (!RenderLock::heldByCurrentTask()) lock.emplace();
    memcpy(renderer.getFrameBuffer(), overlay.frame.get(), renderer.getBufferSize());
    const auto& metrics = UITheme::getInstance().getMetrics();
    renderer.fillRect(overlay.strip.x, overlay.strip.y, overlay.strip.width, overlay.strip.height, false);
    char text[24];
    snprintf(text, sizeof(text), "%u%%", static_cast<unsigned>(percent));
    const int x = overlay.strip.x + (overlay.strip.width - metrics.batteryWidth -
                                     renderer.getTextWidth(SMALL_FONT_ID, text) - BaseTheme::batteryPercentSpacing) /
                                        2;
    const int textY = overlay.strip.y + 6;
    const int iconY = textY + 5;
    // The shared status-bar icon uses USB presence. This strip must distinguish
    // a plugged-in battery from one that is actively charging.
    BaseTheme::drawBatteryOutline(renderer, x, iconY, metrics.batteryWidth, metrics.batteryHeight);
    if (charging) {
      BaseTheme::drawBatteryLightningBolt(renderer, x + 4, iconY + 2, true);
    } else {
      renderer.fillRect(x + 2, iconY + 2, (metrics.batteryWidth - 5) * percent / 100, metrics.batteryHeight - 4, true);
    }
    renderer.drawText(SMALL_FONT_ID, x + metrics.batteryWidth + BaseTheme::batteryPercentSpacing, textY, text);
    if (overlay.monochrome) {
      renderer.displayBuffer(HalDisplay::FAST_REFRESH);
      overlay.paintedPercent = percent;
    } else {
      // Do not flatten grayscale frames when the retained overlay is unavailable.
      if (renderer.displayRetainedGrayscaleOverlay(overlay.strip.x, overlay.strip.y, overlay.strip.width,
                                                   overlay.strip.height)) {
        overlay.paintedPercent = percent;
      }
    }
    memcpy(renderer.getFrameBuffer(), overlay.frame.get(), renderer.getBufferSize());
  }
};

static bool holdPiccoUsbSleep(SleepChargeOverlay* overlay = nullptr) {
  auto draw = overlay ? SleepChargeOverlay::draw : nullptr;
#if CROSSINK_BATTERY_DIAG_LOG
  return powerManager.holdWhileUsbPowered(gpio, draw, overlay,
                                          Storage.ready() ? SleepChargeOverlay::pollChargeComplete : nullptr);
#else
  return powerManager.holdWhileUsbPowered(gpio, draw, overlay);
#endif
}

static bool holdSleepWhileUsbPowered(bool monochrome = false) {
  if (!gpio.isUsbConnected()) return false;
  // One runtime-sized snapshot in PSRAM, only during USB sleep. It restores
  // the draw buffer after each strip; it is never needed on constrained C3s.
  int top, right, bottom, left;
  renderer.getOrientedViewableTRBL(&top, &right, &bottom, &left);
  const int height =
      std::max(renderer.getLineHeight(SMALL_FONT_ID), UITheme::getInstance().getMetrics().batteryHeight) + 16;
  SleepChargeOverlay overlay{
      makePsramByteBufferNoThrow(renderer.getBufferSize()),
      Rect{left, renderer.getScreenHeight() - bottom - height, renderer.getScreenWidth() - left - right, height},
      monochrome};
  if (!overlay.frame) {
    LOG_ERR("MAIN", "No PSRAM for sleep charge strip; retaining sleep image");
    return holdPiccoUsbSleep();
  }
  memcpy(overlay.frame.get(), renderer.getFrameBuffer(), renderer.getBufferSize());
  const bool buttonPressed = holdPiccoUsbSleep(&overlay);
  if (!buttonPressed && overlay.paintedPercent >= 0) {
    std::optional<RenderLock> lock;
    if (!RenderLock::heldByCurrentTask()) lock.emplace();
    if (overlay.monochrome) {
      renderer.displayBuffer(HalDisplay::FAST_REFRESH);
    } else if (!renderer.displayRetainedGrayscaleOverlay(overlay.strip.x, overlay.strip.y, overlay.strip.width,
                                                         overlay.strip.height, true)) {
      LOG_ERR("MAIN", "Could not restore retained sleep image after USB hold");
    }
  }
  return buttonPressed;
}
#endif

void enterDeepSleep(bool fromTimeout) {
#if CROSSINK_APP_INSTANT_WAKE
  // Instant Wake comes back from this sleep into the running device, where the screen that
  // asked for it no longer exists: goToSleep() destroys it. Let that screen's call return
  // first; loop() sleeps at the top of its next pass.
  if (!deferredSleep.pending) {
    deferredSleep.pending = true;
    deferredSleep.fromTimeout = fromTimeout;
  }
#else
  sleepNow(fromTimeout);
#endif
}

static void sleepNow(const bool fromTimeout) {
  HalPowerManager::Lock powerLock;  // Ensure we are at normal CPU frequency for sleep preparation
  const SleepStart start = prepareForSleep(fromTimeout);
#if CROSSINK_APP_INSTANT_WAKE
  if (InstantWakePolicy::sanitizeMinutes(SETTINGS.instantWakeMinutes) != 0 && LightSleep::available()) {
    runInstantWakeSleep(start);
    return;
  }
#endif
  finishSleep(start);
}

// The sleep up to its screen and the files the wake needs: the place saved, the sleep
// screen drawn, Wi-Fi off.
static SleepStart prepareForSleep(const bool fromTimeout) {
#ifndef SIMULATOR
  gpio.stopButtonCapture();
#endif
  SleepStart start;
  // The PIN prompt stands in for where the wake was going: keep that.
  if (!activityManager.isDeviceLock()) APP_STATE.lastSleepFromReader = activityManager.isReaderActivity();
  BatteryUsage::record(BatteryUsage::Event::Sleep);
  // A long-press sleep fires while Power is still down (see BOOKORBIT_SLEEP_SYNC_PAYLOAD_POWER_HELD).
  start.powerHeldAtSleep = gpio.isPressed(HalGPIO::BTN_POWER);

  start.isQuickResumeSleep = SETTINGS.usesQuickResumeSleep(fromTimeout);
  // Every sleep mode leaves a complete retained frame on the e-ink panel. Keep
  // it visible until the first useful reader or Home paint replaces it.
  APP_STATE.showBootScreen = false;

  // Decided before the sleep screen is drawn: the sleep sync draws it again once over,
  // and this first pass records what that second one needs (see SleepScreenPass).
  start.syncBeforeSleep = shouldSyncBookOrbitBeforeSleep();

  // Commit to sleeping before goToSleep() runs the outgoing activity's onExit():
  // a WiFi activity would otherwise silentRestart() here and reboot instead.
  deepSleepInProgress = true;
#if CROSSINK_APP_HOME_WIFI
  HomeWifi::stop();
#endif
#if CROSSINK_SCALABLE_FONTS
  // Save the letters drawn this session while the reader's faces are still
  // open (goToSleep() closes them), and before a sleep sync restarts the chip.
  HalScalableFont::saveGlyphCache();
#endif
  start.monochromeSleepFrame = activityManager.goToSleep(fromTimeout, start.syncBeforeSleep);
  trustedtime::note();
  // Reader exit may already have saved this state. Save after the sleep screen
  // appears, skipping an unchanged snapshot while still retrying failed saves.
  APP_STATE.saveToFile();

  // Checkpoint the wall clock at the last possible moment: if deep sleep loses
  // timekeeping on this hardware, the wake-time restore is then only off by the
  // sleep duration instead of hours (see WallClock).
  WallClock::checkpoint();

  // Refreshes are synchronous; display.deepSleep() also finishes pending
  // display work and power-off, so an extra settle delay serves no purpose.
  if (start.isQuickResumeSleep) {
    saveSleepFrameBuffer();
  } else {
    if (Storage.exists(SLEEP_FRAME_FILE)) {
      // A stale Quick Resume frame must not replace the selected sleep screen during wake.
      Storage.remove(SLEEP_FRAME_FILE);
    }
  }

  if (halClock.isAvailable() && SETTINGS.shouldTrackReadingStats() && SETTINGS.autoBackupStats != 0) {
    ReadingStatsDateTime now;
    if (getCurrentLocalReadingStatsDateTime(now) && !backupGlobalStats(false)) {
      LOG_ERR("MAIN", "Automatic reading-stats backup failed before deep sleep");
    }
  }

  return start;
}

// The rest of the sleep, once its screen is up and the files the wake needs are written.
static void finishSleep(const SleepStart& start) {
  // With Sync on Sleep on, the device now syncs behind the sleep screen, then comes back
  // to sleep through completeSleepAfterSleepSync().
  if (start.syncBeforeSleep) {
    restartIntoSleepSync(start.powerHeldAtSleep, start.isQuickResumeSleep);
  }

  powerDownForDeepSleep(start.monochromeSleepFrame);
}

// Everything that follows the sleep screen and the files written for it. Shared by an
// ordinary sleep and by the one the BookOrbit sleep sync postponed.
static void powerDownForDeepSleep([[maybe_unused]] const bool monochromeSleepFrame) {
  // Last chance to sample: startDeepSleep() cuts the SD rail on X3, so nothing
  // can be written again until the next wake.
  BatteryDiagnosticLog::record(BatteryDiagnosticLog::Event::Sleep, BoardConfig::ACTIVE.name);
  // An ordinary sleep was recorded in enterDeepSleep(); this one ends a sleep sync.
  if (sleepSyncBoot) BatteryUsage::record(BatteryUsage::Event::SyncEnd);
  std::optional<RenderLock> storageSleepLock;
  if (!RenderLock::heldByCurrentTask()) storageSleepLock.emplace();
  libraryScanSleepToken.save(!library::libraryIndexNeedsRefresh());
#if CROSSINK_APP_SLEEP_SYNC_REPEAT
  // Decided while the card still answers: the settings it reads are loaded by now anyway.
  armSleepSyncRepeat();
#endif
  // Flush and stop SDMMC before cutting rails or isolating the bus pads.
#if FREEINK_DEVICE_PICCO && CROSSINK_BATTERY_DIAG_LOG
  // Preserve writes before a potentially hours-long USB hold, then leave the
  // card mounted for a charge-complete row until unplug or button wake.
  const bool storageSynced = !Storage.ready() || !gpio.isUsbConnected() || Storage.syncFilesystem();
  bool usbWakeRequested = false;
  if (storageSynced) {
    Frontlight.setOn(false);
    usbWakeRequested = holdSleepWhileUsbPowered(monochromeSleepFrame);
  }
  const bool storageStopped = storageSynced && Storage.shutdown();
#elif defined(SIMULATOR)
  const bool storageStopped = syncStorageBeforeTransition();
  if (storageStopped) Storage.shutdown();
#else
  const bool storageStopped = Storage.shutdown();
#endif
  if (!storageStopped) {
    deepSleepInProgress = false;
    APP_STATE.quickLockResumePending = false;
    APP_STATE.quickLockRestoreFrontlight = false;
    if (buttonShortcutController.isQuickLocked()) {
      buttonShortcutController.toggleQuickLock(millis(), buttonShortcutController.quickLockTrigger());
    }
#ifndef SIMULATOR
    gpio.startButtonCapture();
#endif
    queueStorageSaveAlert();
    activityManager.goHome();
    return;
  }

#if FREEINK_DEVICE_PICCO && !CROSSINK_BATTERY_DIAG_LOG
  // The I2C light retains its state through sleep. Keep the saved preference.
  Frontlight.setOn(false);
  const bool usbWakeRequested = holdSleepWhileUsbPowered(monochromeSleepFrame);
#endif
  putTiltSensorToSleepForDeepSleep();
  display.deepSleep();
  mirrorWakeShortPressToNvs();
  LOG_DBG("MAIN", "Entering deep sleep");

#if FREEINK_DEVICE_PICCO
  if (usbWakeRequested) {
    // A short press may already be released after display shutdown. Preserve
    // the accepted wake through reset instead of depending on its GPIO level.
    piccoUsbWakeToken.arm();
    ESP.restart();
    return;
  }
#endif
  powerManager.startDeepSleep(gpio, SETTINGS.keepClockInSleep != 0);
}

// Below this, a Wi-Fi session risks browning the device out in the middle of an SD write.
constexpr uint16_t SLEEP_SYNC_MIN_BATTERY_PERCENT = 10;
// The sleep sync's wake press when a short press wakes the device: just long enough to
// debounce, as the watcher samples every 10 ms. Otherwise it takes the device's long press.
constexpr unsigned long SLEEP_SYNC_SHORT_WAKE_PRESS_MS = 20;

static bool shouldSyncBookOrbitBeforeSleep() {
  if (sleepSyncBoot) return false;
  if (!BOOKORBIT_STORE.getSyncOnSleep() || !BOOKORBIT_STORE.hasCredentials()) return false;
  const std::string& bookPath = APP_STATE.openEpubPath;
  const bool bookOpen = !bookPath.empty() && FsHelpers::hasEpubExtension(bookPath) && Storage.exists(bookPath.c_str());
  // With no book open there is still the BookOrbit Home to refresh (and, on the PSRAM
  // boards, the recent books' positions), or the missing books to download.
  if (!bookOpen && !UITheme::hasBookOrbitHome() && !BOOKORBIT_STORE.getAutoDownload()) return false;
  if (WIFI_STORE.getCredentialCount() == 0) return false;
  const uint16_t battery = powerManager.getBatteryPercentage();
  if (battery < SLEEP_SYNC_MIN_BATTERY_PERCENT && !gpio.isUsbConnected()) {
    LOG_INF("SLP", "Battery at %u%%: no BookOrbit sync before this sleep", static_cast<unsigned>(battery));
    return false;
  }
  return true;
}

// The sleep sync's restarts, into it and out of it as a wake, happen inside a sleep and
// behind its screen: restartWithSilentToken() refuses during a sleep and draws a popup.
// The caller sets the token. requireFlush: give up, clearing the token, when the SD card
// cannot be flushed first, as restartWithSilentToken() does.
static bool restartForSleepSync(const bool requireFlush) {
  if (!syncStorageBeforeTransition()) {
    LOG_ERR("SLP", "SD card not flushed before the BookOrbit sleep sync restart");
    if (requireFlush) {
      silentRebootMagic = 0;
      silentRebootTarget = 0;
      silentRebootPayload = 0;
      return false;
    }
  }
  silentRebootTarget |= SILENT_REBOOT_FRONTLIGHT_VALID;
  if (Frontlight.isOn()) silentRebootTarget |= SILENT_REBOOT_FRONTLIGHT_ON;
#ifdef SIMULATOR
  SimulatorLifecycle::setSilentRebootToken(silentRebootMagic, silentRebootTarget, silentRebootPayload);
#endif
  ESP.restart();
  return true;
}

// Hands the rest of this sleep to a minimal network boot: the session that is ending
// fragmented the heap, and Wi-Fi plus TLS need what a fresh boot leaves (see
// silentRestartToNetwork()). Unlike the other network restarts it draws no popup, so
// the sleep screen stays on the panel for the whole sync. Returns only when the SD
// card could not be flushed, and the device then sleeps without the sync.
static void restartIntoSleepSync(const bool powerHeldAtSleep, const bool isQuickResumeSleep) {
  LOG_INF("SLP", "Restarting into the BookOrbit sleep sync");
  // The light goes out with the sleep screen, not once the sync is over.
  Frontlight.setOn(false);
  clearSilentRestartReaderPageBuild();
  silentRebootTarget = static_cast<uint32_t>(NetworkBootTarget::BOOKORBIT_SLEEP_SYNC);
  silentRebootPayload = (powerHeldAtSleep ? BOOKORBIT_SLEEP_SYNC_PAYLOAD_POWER_HELD : 0) |
                        (isQuickResumeSleep ? BOOKORBIT_SLEEP_SYNC_PAYLOAD_QUICK_RESUME : 0) |
                        (library::libraryIndexNeedsRefresh() ? 0 : BOOKORBIT_SLEEP_SYNC_PAYLOAD_LIBRARY_CURRENT);
  silentRebootMagic = SILENT_REBOOT_MAGIC;
  restartForSleepSync(true);
}

static bool startBookOrbitSleepSync(const uint32_t payload) {
  sleepSyncAfterQuickResumeSleep = (payload & BOOKORBIT_SLEEP_SYNC_PAYLOAD_QUICK_RESUME) != 0;
  // The sync leaves the books on the card alone, so a Library index that was current when
  // the device went to sleep is still current when it finishes going to sleep.
  if ((payload & BOOKORBIT_SLEEP_SYNC_PAYLOAD_LIBRARY_CURRENT) != 0) library::restoreLibraryIndexAfterSleep();
  // The wake press is the one the sleeping device would have answered: any press when
  // a short press wakes it, the long press that also unlocks Quick Lock otherwise.
  const bool shortPressWakes = SETTINGS.shortPowerPressWakes();
  const unsigned long holdMs =
      shortPressWakes ? SLEEP_SYNC_SHORT_WAKE_PRESS_MS : SETTINGS.getPowerButtonLongPressDuration();
  // Started before Wi-Fi comes up, so its small stack is not carved out of the heap the
  // TLS session needs. The sync blocks loop() inside Wi-Fi and TLS calls for seconds at a
  // time, so the button handling there cannot see a press made meanwhile: this task
  // samples it and remembers the press until the sync reaches a step it can stop at.
  if (!sleepSyncWakeWatcher.start(holdMs, (payload & BOOKORBIT_SLEEP_SYNC_PAYLOAD_POWER_HELD) != 0)) return false;
  return startGlobalBookOrbitSync(true, 0, true);
}

bool sleepSyncWakeRequested() { return sleepSyncWakeWatcher.wakeRequested(); }

void wakeFromSleepSync() {
  sleepSyncWakeWatcher.stop();
  LOG_INF("SLP", "Woken during the BookOrbit sleep sync; restarting as a power-button wake");
  clearSilentRestartReaderPageBuild();
  silentRebootTarget = 0;
  silentRebootPayload = 0;
  silentRebootMagic = SLEEP_SYNC_WAKE_MAGIC;
  // A wake the user asked for: restart even if the card would not flush.
  restartForSleepSync(false);
}

#if CROSSINK_APP_SLEEP_SYNC_REPEAT
// Every deep sleep comes through here. Only the one that ends a sleep sync wakes for the
// next: an ordinary sleep has its sync at its start, and a sleep without one wants none.
static void armSleepSyncRepeat() {
  sleepSyncRepeatMagic = 0;
#ifndef SIMULATOR
  // A sleep cancelled after arming (the card would not shut down) must not leave the timer
  // for the next one.
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_TIMER);
#endif
  if (!sleepSyncBoot) return;
  if (!BOOKORBIT_STORE.getSyncOnSleep() || !BOOKORBIT_STORE.hasCredentials() || WIFI_STORE.getCredentialCount() == 0) {
    return;
  }
  const uint8_t hours = BookOrbitSleepSyncRepeat::sanitizeHours(BOOKORBIT_STORE.getSleepSyncRepeatHours());
  const uint16_t battery = powerManager.getBatteryPercentage();
  const bool usb = gpio.isUsbConnected();
  if (!BookOrbitSleepSyncRepeat::shouldArm(hours, battery, usb)) {
    if (hours != 0) {
      LOG_INF("SLP", "Sync While Asleep: battery at %u%%, sleeping until woken", static_cast<unsigned>(battery));
    }
    return;
  }
  sleepSyncRepeatSeconds = static_cast<uint32_t>(hours) * 3600u;
  // Like restartIntoSleepSync(): Power is not down, the sleep screen is the one this sync
  // drew again, and the sync left the Library index current.
  sleepSyncRepeatPayload = (sleepSyncAfterQuickResumeSleep ? BOOKORBIT_SLEEP_SYNC_PAYLOAD_QUICK_RESUME : 0) |
                           (library::libraryIndexNeedsRefresh() ? 0 : BOOKORBIT_SLEEP_SYNC_PAYLOAD_LIBRARY_CURRENT);
#ifndef SIMULATOR
  esp_sleep_enable_timer_wakeup(BookOrbitSleepSyncRepeat::intervalUs(hours));
#endif
  sleepSyncRepeatMagic = SLEEP_SYNC_REPEAT_MAGIC;
  LOG_INF("SLP", "Sync While Asleep: next sleep sync in %u h", static_cast<unsigned>(hours));
}

#ifndef SIMULATOR
// At the very start of setup(): a timer wake from the sleep that armed the repeat restarts
// straight into the sleep sync, the way restartIntoSleepSync() does, so that boot is the
// sleep sync boot every sync takes. Nothing has touched the panel yet: the sleep screen stays.
static void startSleepSyncRepeatIfDue(const esp_reset_reason_t resetReason,
                                      const esp_sleep_wakeup_cause_t wakeupCause) {
  const bool armed = sleepSyncRepeatMagic == SLEEP_SYNC_REPEAT_MAGIC;
  sleepSyncRepeatMagic = 0;
  if (!armed || resetReason != ESP_RST_DEEPSLEEP) return;
  if (wakeupCause != ESP_SLEEP_WAKEUP_TIMER) {
    sleepSyncRepeatWasArmed = true;
    return;
  }
  clearSilentRestartReaderPageBuild();
  // The light went out with the sleep screen.
  silentRebootTarget = static_cast<uint32_t>(NetworkBootTarget::BOOKORBIT_SLEEP_SYNC) | SILENT_REBOOT_FRONTLIGHT_VALID;
  silentRebootPayload = sleepSyncRepeatPayload;
  silentRebootMagic = SILENT_REBOOT_MAGIC;
  ESP.restart();
}

static void rearmSleepSyncRepeatAfterFalseWake() {
  if (!sleepSyncRepeatWasArmed || sleepSyncRepeatSeconds == 0) return;
  // Counted from now, not from the sleep's start: the RTC cannot tell how long is left.
  esp_sleep_enable_timer_wakeup(static_cast<uint64_t>(sleepSyncRepeatSeconds) * 1000000ULL);
  sleepSyncRepeatMagic = SLEEP_SYNC_REPEAT_MAGIC;
}
#endif
#endif

// The sleep screen loses contrast while the sync runs behind it: draw it again over the
// faded one. The Quick Resume frame is the page shown before sleep, which this boot never
// drew, so it is displayed again from its file, which stays for the wake. Any other
// screen is drawn again from what the first pass recorded (see SleepScreenPass), directly
// rather than through the activity stack: the sleep sync activity calling this is still
// running.
// Returns whether the screen left on the panel is a complete black and white frame.
static bool redrawSleepScreenAfterSleepSync() {
  LOG_INF("SLP", "Drawing the sleep screen again after the BookOrbit sleep sync");
  if (sleepSyncAfterQuickResumeSleep) {
    HalFile file;
    if (!Storage.openFileForRead("SLP", SLEEP_FRAME_FILE, file)) return false;
    const size_t bufferSize = display.getBufferSize();
    const size_t bytesRead = file.read(display.getFrameBuffer(), bufferSize);
    file.close();
    if (bytesRead != bufferSize) {
      LOG_ERR("SLP", "Quick Resume frame came up short; leaving the sleep screen as is");
      return false;
    }
    renderer.displayBuffer(HalDisplay::HALF_REFRESH, true);
    return false;
  }
  SleepActivity sleepScreen(renderer, mappedInputManager, false, APP_STATE.openEpubPath, false,
                            GfxRenderer::Orientation::Portrait, SleepScreenPass::Redraw);
  sleepScreen.onEnter();
  sleepScreen.onExit();
  return sleepScreen.hasMonochromeFrame();
}

void completeSleepAfterSleepSync() {
  // A press that landed during the last step still wakes the device, and so does one
  // made while the sleep screen is drawn again.
  if (sleepSyncWakeWatcher.wakeRequested()) wakeFromSleepSync();
  const bool monochromeSleepFrame = redrawSleepScreenAfterSleepSync();
  if (sleepSyncWakeWatcher.wakeRequested()) wakeFromSleepSync();
  sleepSyncWakeWatcher.stop();

  HalPowerManager::Lock powerLock;
  deepSleepInProgress = true;
  // NTP may have just corrected the clock; the checkpoint has to hold the time the
  // device actually went to sleep at (see WallClock), and so does the plugins' trusted time.
  trustedtime::note();
  WallClock::checkpoint();
  powerDownForDeepSleep(monochromeSleepFrame);
}

void setupDisplayAndFonts(const bool seamless, const bool loadReaderResources, const bool useReaderRenderStack) {
#ifdef SIMULATOR
  (void)seamless;
  display.begin();
#else
  display.begin(seamless);
#endif
  renderer.begin();
  renderer.setViewableInsets(HalScreenCalibration::load());
  display.setInverted(SETTINGS.screenInverted != 0);
  // FreeInkUI headers need more than 4 KB once the render loop and nested
  // screen builders share the task stack. Some S3 network flows can render a
  // parent screen before their deferred Wi-Fi child is promoted, so their
  // caller selects the reader-sized stack. Lightweight network targets use
  // 8 KB; reader rendering retains its 16 KB budget.
  activityManager.begin(useReaderRenderStack ? READER_RENDER_TASK_STACK_BYTES : NETWORK_RENDER_TASK_STACK_BYTES);

  // Initialize font decompressor for compressed reader fonts
  if (!fontDecompressor.init()) {
    LOG_ERR("MAIN", "Font decompressor init failed");
  }
  fontCacheManager.setFontDecompressor(&fontDecompressor);
  renderer.setFontCacheManager(&fontCacheManager);

#if !CROSSINK_SCALABLE_FONTS
  renderer.insertFont(LEXENDDECA_10_FONT_ID, lexenddeca10FontFamily.withSize(LEXENDDECA_10_FONT_ID, 10));
  renderer.insertFont(LEXENDDECA_12_FONT_ID, lexenddeca12FontFamily.withSize(LEXENDDECA_10_FONT_ID, 12));
  renderer.insertFont(LEXENDDECA_14_FONT_ID, lexenddeca14FontFamily.withSize(LEXENDDECA_10_FONT_ID, 14));
  renderer.insertFont(LEXENDDECA_16_FONT_ID, lexenddeca16FontFamily.withSize(LEXENDDECA_10_FONT_ID, 16));
  renderer.insertFont(BITTER_10_FONT_ID, bitter10FontFamily.withSize(BITTER_10_FONT_ID, 10));
  renderer.insertFont(BITTER_12_FONT_ID, bitter12FontFamily.withSize(BITTER_10_FONT_ID, 12));
  renderer.insertFont(BITTER_14_FONT_ID, bitter14FontFamily.withSize(BITTER_10_FONT_ID, 14));
  renderer.insertFont(BITTER_16_FONT_ID, bitter16FontFamily.withSize(BITTER_10_FONT_ID, 16));
#endif
  renderer.insertFont(UI_10_FONT_ID, ui10FontFamily);
  renderer.insertFont(UI_12_FONT_ID, ui12FontFamily);
  renderer.insertFont(SMALL_FONT_ID, smallFontFamily);
  // Network screens can return Home without another reboot. Keep the lookup
  // callback available for the next reader, without loading font data here.
  sdFontSystem.begin(renderer, loadReaderResources);
  if (!loadReaderResources) {
    LOG_DBG("MAIN", "Deferring SD reader fonts for minimal network boot");
  }
  // Startup notices and minimal-network screens use translated UI text too.
  filenameFontSystem.ensureLoaded(renderer);
}

// Where an ordinary boot or wake goes once the Device PIN, if any, is entered.
struct PendingBootRoute {
  bool reader = false;
  HalDisplay::RefreshMode homeRefreshMode = HalDisplay::FAST_REFRESH;
  bool allowFastInitialReaderRefresh = false;
  bool quickResumeFrameVisible = false;
};
static PendingBootRoute pendingBootRoute;

static bool deviceLockApplies() {
#if CROSSINK_APP_CAP_TOUCH
  // Touch boards have no number pad for the prompt yet, so they never show it.
  return false;
#else
  return DevicePinStore::isSet();
#endif
}

void finishBootRoute() {
  if (!pendingBootRoute.reader) {
    LOG_INF("BOOT", "Boot route: home");
    activityManager.goHome(HomeMenuItem::NONE, pendingBootRoute.homeRefreshMode);
    return;
  }
  // Clear app state to avoid getting into a boot loop if the epub doesn't load. Done
  // here rather than before the PIN prompt, so a sleep at the prompt keeps the book.
  const auto path = APP_STATE.openEpubPath;
  LOG_INF("BOOT", "Boot route: reader");
  APP_STATE.openEpubPath = "";
  APP_STATE.readerActivityLoadCount++;
  APP_STATE.saveToFile();
  activityManager.goToReader(path, false, pendingBootRoute.allowFastInitialReaderRefresh, false,
                             pendingBootRoute.quickResumeFrameVisible);
}

// An ordinary boot or wake resumes the book it went to sleep in, unless no book is open, the
// last sleep was not from the reader, Back is held, or the reader crashed on its last open
// (readerActivityLoadCount > 0).
static bool bootOpensReader() {
  return !APP_STATE.openEpubPath.empty() && APP_STATE.lastSleepFromReader &&
         !mappedInputManager.isPressed(MappedInputManager::Button::Back) && APP_STATE.readerActivityLoadCount == 0;
}

// An ordinary boot or wake, with pendingBootRoute filled in: the Device PIN comes first when
// one is set.
static void startBootRoute() {
  if (!deviceLockApplies()) {
    finishBootRoute();
    return;
  }
  auto lock = makeUniqueNoThrow<DevicePinActivity>(renderer, mappedInputManager, DevicePinActivity::Mode::Unlock);
  if (!lock) {
    LOG_ERR("MAIN", "OOM: Device PIN prompt; opening without it");
    finishBootRoute();
    return;
  }
  // The prompt repaints the panel, so the retained sleep frame is no baseline for the
  // first page after it.
  pendingBootRoute.allowFastInitialReaderRefresh = false;
  pendingBootRoute.quickResumeFrameVisible = false;
  pendingBootRoute.homeRefreshMode = HalDisplay::FAST_REFRESH;
  activityManager.replaceActivity(std::move(lock));
}

#if CROSSINK_APP_INSTANT_WAKE
// Keeps a held Power press from waking the chip the moment it sleeps: the press that put
// it to sleep, or one that did not qualify as a wake.
constexpr uint32_t INSTANT_WAKE_RELEASE_WAIT_MS = 5000;

// The restart an Instant Wake falls back on when the device cannot resume in place: the
// next boot is an ordinary power-button wake.
static void restartAsPowerButtonWake() {
  clearSilentRestartReaderPageBuild();
  silentRebootTarget = 0;
  silentRebootPayload = 0;
  silentRebootMagic = SLEEP_SYNC_WAKE_MAGIC;
  // A wake the user asked for: restart even if the card would not flush.
  restartForSleepSync(false);
}

static uint32_t instantWakeWindowMs() {
  uint32_t windowMs = InstantWakePolicy::windowMs(SETTINGS.instantWakeMinutes);
#ifdef SIMULATOR
  // Scenarios cannot wait out real minutes.
  if (const char* simMs = std::getenv("CROSSINK_SIM_INSTANT_WAKE_MS")) {
    windowMs = static_cast<uint32_t>(std::strtoul(simMs, nullptr, 10));
  }
#endif
  return windowMs;
}

// A Power press in the light sleep: the device comes back as a power-button boot would
// (Battery Use, Quick Lock, Device PIN, then the book or Home), without the boot. The
// screens were closed by goToSleep() as for any sleep, and the panel still shows the sleep
// screen.
static void wakeFromLightSleep(const SleepStart& start) {
  deepSleepInProgress = false;
  // Nothing was released, but a card pulled out meanwhile has to be mounted again.
  if (!Storage.ready() || !Storage.exists("/.crosspoint")) {
    LOG_ERR("SLP", "Instant Wake: SD card not answering; restarting as a power-button wake");
    restartAsPowerButtonWake();
    return;
  }
  LOG_INF("SLP", "Instant Wake: woken in place");
  BatteryUsage::record(BatteryUsage::Event::Wake);
  // As a power-button boot does: a later ordinary boot shows the splash again.
  APP_STATE.showBootScreen = true;
  // A wake starts unlocked, as one from deep sleep does.
  APP_STATE.quickLockResumePending = false;
  APP_STATE.quickLockRestoreFrontlight = false;
  APP_STATE.saveToFile();
  if (buttonShortcutController.isQuickLocked()) {
    buttonShortcutController.toggleQuickLock(millis(), buttonShortcutController.quickLockTrigger());
    x4ProHomeKeyTapPending = false;
    mappedInputManager.clearInjectedReleases();
    activityManager.notifyInputLockChanged(false);
  }
  {
    // The sleep screen can leave its own colours and the reader's turn on the renderer.
    // A boot starts from portrait and the saved Night Mode (setupDisplayAndFonts()).
    RenderLock lock;
    renderer.setOrientation(GfxRenderer::Orientation::Portrait);
    display.setInverted(SETTINGS.screenInverted != 0);
  }
#ifndef SIMULATOR
  gpio.startButtonCapture();
#endif
  // The wake press, as after a boot: its release is no short-press action.
  wakePowerReleasePending = true;
  powerButtonReleasedSinceWake = false;
  mappedInputManager.suppressNextPowerRelease();
  mappedInputManager.suppressNextPowerConfirmRelease();
  allowSleepAt = millis() + 2000;
#if CROSSINK_APP_HOME_WIFI
  // Counts as a press, so Wi-Fi at Home does not take the hours asleep for idle time.
  HomeWifi::onUserInput();
#endif

  // The panel holds the sleep screen, and its controller the same frame: a black and white
  // one is a baseline the first paint can change quickly.
  pendingBootRoute = PendingBootRoute{};
  if (bootOpensReader()) {
    pendingBootRoute.reader = true;
    pendingBootRoute.allowFastInitialReaderRefresh = start.monochromeSleepFrame;
    pendingBootRoute.quickResumeFrameVisible = start.isQuickResumeSleep;
  } else {
    pendingBootRoute.homeRefreshMode = start.monochromeSleepFrame ? HalDisplay::FAST_REFRESH : HalDisplay::HALF_REFRESH;
  }
  startBootRoute();
}

// The end of a sleep under Instant Wake (see InstantWakePolicy.h): light sleep for the
// chosen minutes, then either a wake in place or the rest of the ordinary sleep.
static void runInstantWakeSleep(const SleepStart& start) {
  // Everything the sleep writes is written; flush it, so a wake that never comes loses
  // nothing. A card that cannot flush gets the ordinary sleep, which handles that.
  if (!syncStorageBeforeTransition()) {
    LOG_ERR("SLP", "Instant Wake: SD card not flushed; sleeping the ordinary way");
    finishSleep(start);
    return;
  }
  putTiltSensorToSleepForDeepSleep();
  uint32_t remainingMs = instantWakeWindowMs();
  LOG_INF("SLP", "Instant Wake: light sleep for up to %lu s", static_cast<unsigned long>(remainingMs / 1000));
  const bool shortPressWakes = SETTINGS.shortPowerPressWakes();
  uint8_t falseWakes = 0;
  auto next = InstantWakePolicy::Next::SleepAgain;
  while (next == InstantWakePolicy::Next::SleepAgain) {
    LightSleep::waitForPowerRelease(INSTANT_WAKE_RELEASE_WAIT_MS);
    const unsigned long sleptAt = millis();
    const auto wake = LightSleep::sleepFor(remainingMs);
    const unsigned long sleptMs = millis() - sleptAt;
    remainingMs = sleptMs >= remainingMs ? 0 : remainingMs - static_cast<uint32_t>(sleptMs);
    const bool qualified = wake == InstantWakePolicy::Wake::PowerButton &&
                           LightSleep::pressQualifies(shortPressWakes, SETTINGS.getPowerButtonLongPressDuration());
    if (wake != InstantWakePolicy::Wake::Timer && !qualified) ++falseWakes;
    next = InstantWakePolicy::afterWake(wake, qualified, remainingMs, falseWakes);
  }
  if (next == InstantWakePolicy::Next::WakeUp) {
    wakeFromLightSleep(start);
    return;
  }
  LOG_INF("SLP", "Instant Wake: window over (%u false wakes); finishing the sleep", static_cast<unsigned>(falseWakes));
  // The sleep goes on from here: the clock checkpoint has to hold this moment (see
  // WallClock), and the sleep sync's wake watcher has to know about a press still down.
  trustedtime::note();
  WallClock::checkpoint();
  SleepStart rest = start;
  rest.powerHeldAtSleep = LightSleep::powerHeld();
  finishSleep(rest);
}
#endif

void setup() {
#ifdef SIMULATOR
  SimulatorLifecycle::restoreSilentRebootToken(silentRebootMagic, silentRebootTarget, silentRebootPayload);
#endif
  BoardConfig::holdPowerRails();

  const esp_reset_reason_t rawResetReason = esp_reset_reason();
  if (rawResetReason != ESP_RST_DEEPSLEEP &&
      !(rawResetReason == ESP_RST_SW && silentRebootMagic == SILENT_REBOOT_MAGIC)) {
    ProgressBookIterator::resetLegacyLookups();
  }
  const esp_sleep_wakeup_cause_t rawWakeupCause = esp_sleep_get_wakeup_cause();
#if CROSSINK_APP_SLEEP_SYNC_REPEAT && !defined(SIMULATOR)
  // Sync While Asleep: a timer wake restarts into the sleep sync here and never returns.
  startSleepSyncRepeatIfDue(rawResetReason, rawWakeupCause);
#endif
#if FREEINK_DEVICE_PICCO
  const bool usbSleepWake = piccoUsbWakeToken.consume(rawResetReason == ESP_RST_SW);
#else
  constexpr bool usbSleepWake = false;
#endif
  if (libraryScanSleepToken.consume(rawResetReason == ESP_RST_DEEPSLEEP)) library::restoreLibraryIndexAfterSleep();

#ifdef ENABLE_SERIAL_LOG
#ifdef CROSSPOINT_WAIT_FOR_USB_SERIAL
  // Development builds preserve reliable early CDC logs; release builds let
  // enumeration proceed asynchronously so users do not pay this startup cost.
  delay(250);
#endif
  // Web Serial sends file data in 256-byte chunks and waits for a 1-byte ACK.
  // Native USB CDC needs a larger queue because TinyUSB can deliver several
  // chunks before the cooperative transfer loop runs.
#if !defined(SIMULATOR) && FREEINK_DEVICE_X4PRO && !ARDUINO_USB_MODE
  logSerial.setRxBufferSize(4096);
#else
  logSerial.setRxBufferSize(1024);
#endif
#if ARDUINO_USB_MODE
  logSerial.setTxBufferSize(1024);
#endif
  Serial.begin(115200);
#if !defined(SIMULATOR) && FREEINK_DEVICE_X4PRO && !ARDUINO_USB_MODE
  UsbSerialFileTransfer::registerUsbCdcOverflowHandler();
#endif
#if !defined(SIMULATOR) && LOG_SERIAL_HAS_TX_TIMEOUT
  logSerial.setTxTimeoutMs(1);  // This is a load-bearing 1. Do not modify.
#endif
#endif

  HalSystem::begin();
  // checkPanic() clears the watchdog capture marker after a successful SD
  // dump, so retain the boot classification for the later activity route.
  const bool rebootedFromPanic = HalSystem::isRebootFromPanic();
  // rtcUpMs counts from power-on, so on a POWERON reset it is the cold-boot latency
  // up to this line.
#ifdef SIMULATOR
  const unsigned long long rtcUpMs = 0;
#else
  const unsigned long long rtcUpMs = esp_rtc_get_time_us() / 1000;
#endif
  LOG_INF("BOOT", "Reset diagnostic: reset=%d(%s) sleepWake=%d(%s) rtcUpMs=%llu", static_cast<int>(rawResetReason),
          resetReasonName(rawResetReason), static_cast<int>(rawWakeupCause), wakeupCauseName(rawWakeupCause), rtcUpMs);

  // Read-and-clear so a panic later in setup() doesn't loop into silent reboot.
  // Validate the target too — RTC_NOINIT memory is uninitialized on cold boot.
  const bool isSilentReboot = (silentRebootMagic == SILENT_REBOOT_MAGIC);
  // Power was pressed during the BookOrbit sleep sync: this boot is the wake it stands for.
  const bool isSleepSyncWake = (silentRebootMagic == SLEEP_SYNC_WAKE_MAGIC);
  const bool hasRestartFrontlight = (silentRebootTarget & SILENT_REBOOT_FRONTLIGHT_VALID) != 0;
  const bool restartFrontlightOn = (silentRebootTarget & SILENT_REBOOT_FRONTLIGHT_ON) != 0;
  silentRebootTarget &= ~(SILENT_REBOOT_FRONTLIGHT_VALID | SILENT_REBOOT_FRONTLIGHT_ON);
  const bool isValidSilentTarget =
      silentRebootTarget <= SILENT_REBOOT_TARGET_READER || isNetworkBootTargetValue(silentRebootTarget);
  const uint32_t snapshotTarget = (isSilentReboot && isValidSilentTarget) ? silentRebootTarget : 0;
  const uint32_t rawSnapshotPayload = (isSilentReboot && isValidSilentTarget) ? silentRebootPayload : 0;
  // The Home menu entry the restart was made from (SILENT_RESTART_HOME_MENU_*), which no
  // target reads as its own payload.
  activityManager.setHomeMenuReturn(
      homeMenuItemFromValue((rawSnapshotPayload & SILENT_RESTART_HOME_MENU_MASK) >> SILENT_RESTART_HOME_MENU_SHIFT));
  const uint32_t snapshotPayload = rawSnapshotPayload & ~SILENT_RESTART_HOME_MENU_MASK;
  const bool cleanImageBaseOnEntry =
      snapshotTarget == SILENT_REBOOT_TARGET_READER && (snapshotPayload & SILENT_REBOOT_READER_CLEAN_IMAGE_BASE) != 0;
  const bool isNetworkResume = snapshotTarget >= static_cast<uint32_t>(NetworkBootTarget::OTA);
  sleepSyncBoot = snapshotTarget == static_cast<uint32_t>(NetworkBootTarget::BOOKORBIT_SLEEP_SYNC);
  // Network screens need the reader-sized render stack on S3, including OTA
  // and KOReader Auth after their Wi-Fi child completes. C3 retains the smaller
  // network stack to preserve internal RAM.
  const bool useReaderRenderStack = !isNetworkResume || FREEINK_MCU_S3;
  silentRebootMagic = 0;
  silentRebootTarget = 0;
  silentRebootPayload = 0;
  if (!isSilentReboot || snapshotTarget != SILENT_REBOOT_TARGET_READER) {
    clearSilentRestartReaderPageBuild();
  }

  gpio.begin();
#if FREEINK_DEVICE_PICCO
  // Latch the boot position without changing the saved firmware state.
  piccoSlideSwitch.update(gpio.isToggleSwitchOn());
#endif
  // Sticky shares Confirm and Power on one GPIO. Emit Power first so the
  // configured shortcut wins; MappedInputManager mirrors it back to Confirm
  // only on screens that explicitly allow the fallback.
  gpio.setSharedConfirmPowerShortPressEmitsPower(true);
  powerManager.begin();
#if FREEINK_DEVICE_PICCO
  powerManager.restoreBatteryAfterSleep(usbSleepWake);
#endif

  const auto wakeupReason =
      (isSleepSyncWake || usbSleepWake) ? HalGPIO::WakeupReason::PowerButton : gpio.getWakeupReason();
#ifndef SIMULATOR
  const bool shortPressWakes = readWakeShortPressFromNvs();
  const bool keepLatchInSleep = readWakeKeepLatchFromNvs();
  // The sleep sync's watcher has already judged a sleep-sync wake's press.
  if (wakeupReason == HalGPIO::WakeupReason::PowerButton && !isSleepSyncWake && !usbSleepWake &&
      !(FREEINK_DEVICE_PICCO && gpio.isUsbConnected()) &&
      !gpio.verifyPowerButtonWakeup(shortPressWakes, CrossPointSettings::POWER_BUTTON_LONG_PRESS_MS)) {
    LOG_DBG("MAIN", "Power-button wake not held through verification, sleeping");
#if CROSSINK_APP_SLEEP_SYNC_REPEAT
    rearmSleepSyncRepeatAfterFalseWake();
#endif
    powerManager.startDeepSleep(gpio, keepLatchInSleep);
  }
#endif

#ifndef SIMULATOR
  // X4 Pro and X4 Classic both map Up to the GPIO0 boot strap. Use Down for
  // recovery so holding the recovery chord cannot strand either S3 board in a
  // boot-mode loop.
  const auto recoveryButton = (BoardConfig::isX4Pro() || CROSSINK_APP_DEVICE_X4CLASSIC)
                                  ? MappedInputManager::Button::Down
                                  : MappedInputManager::Button::Up;
  const bool recoveryFirmwareMode = wakeupReason == HalGPIO::WakeupReason::PowerButton && !BoardConfig::isPaperMono() &&
                                    !FREEINK_DEVICE_PICCO && mappedInputManager.isPressed(recoveryButton);
#else
  const bool recoveryFirmwareMode = false;
#endif

  halTiltSensor.begin();
  halClock.begin();
#ifndef SIMULATOR
  // Convert the RTC's UTC calendar without depending on the display timezone.
  uint16_t rtcYear;
  uint8_t rtcMonth, rtcDay, rtcHour, rtcMinute, rtcSecond;
  if (halClock.getReadingDateTime(rtcYear, rtcMonth, rtcDay, rtcHour, rtcMinute, rtcSecond)) {
    int year = rtcYear - (rtcMonth <= 2);
    const int era = year / 400;
    const unsigned yoe = year - era * 400;
    const unsigned doy = (153 * (rtcMonth + (rtcMonth > 2 ? -3 : 9)) + 2) / 5 + rtcDay - 1;
    const int64_t days = era * 146097LL + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
    trustedtime::adopt(days * 86400 + rtcHour * 3600 + rtcMinute * 60 + rtcSecond);
  }
#endif
  trustedtime::init();

#if FREEINK_DEVICE_X4 || FREEINK_DEVICE_X3
  LOG_INF("MAIN", "Hardware detect: %s", gpio.deviceIsX3() ? "X3" : "X4");
  LOG_INF("BOOT", "Post-GPIO diagnostic: device=%s usb=%d silentReboot=%d silentTarget=%lu",
          gpio.deviceIsX3() ? "X3" : "X4", gpio.isUsbConnected() ? 1 : 0, isSilentReboot ? 1 : 0,
          static_cast<unsigned long>(snapshotTarget));
#else
#ifdef SIMULATOR
  LOG_INF("MAIN", "Device: Simulator");
#else
  LOG_INF("MAIN", "Device: %s", BoardConfig::ACTIVE.name);
#endif
#endif

  LOG_INF("BOOT", "Wake route: %s", wakeupRouteName(wakeupReason));
  wakePowerReleasePending = wakeupReason == HalGPIO::WakeupReason::PowerButton;
#if FREEINK_DEVICE_PICCO && !defined(SIMULATOR)
  // A Picco cold boot can report Other even when Power is physically held.
  if (wakeupReason == HalGPIO::WakeupReason::Other && gpio.isPowerButtonPhysicallyPressed()) {
    wakePowerReleasePending = true;
  }
#endif
  if (wakePowerReleasePending) {
    mappedInputManager.suppressNextPowerRelease();
    mappedInputManager.suppressNextPowerConfirmRelease();
  }
  switch (wakeupReason) {
    case HalGPIO::WakeupReason::PowerButton:
      break;
    case HalGPIO::WakeupReason::AfterUSBPower:
#if FREEINK_DEVICE_EEGO_A4
      // Native-USB resets after flashing can report POWERON. Keep A4 awake
      // so a flash or USB Drive exit cannot immediately send it back to sleep.
      LOG_INF("BOOT", "AfterUSBPower route: continuing EEGO A4 boot");
      break;
#endif
      LOG_INF("BOOT", "AfterUSBPower route: returning to sleep");
#if FREEINK_DEVICE_PICCO
      // Keep the retained screen and use the normal USB sleep/wake path.
      Frontlight.begin(0, 0, false);
      putTiltSensorToSleepForDeepSleep();
#if CROSSINK_BATTERY_DIAG_LOG
      // A cable-only boot reaches this sleep path before the normal SD mount.
      if (!Storage.begin()) LOG_ERR("BATLOG", "SD unavailable during USB sleep");
#endif
      {
        const bool buttonPressed = holdPiccoUsbSleep();
#if CROSSINK_BATTERY_DIAG_LOG
        if (Storage.ready() && !Storage.shutdown()) {
          LOG_ERR("BATLOG", "USB sleep SD shutdown failed; continuing normal boot");
          break;
        }
#endif
        if (buttonPressed) {
          piccoUsbWakeToken.arm();
          ESP.restart();
          return;
        }
      }
#endif
      powerManager.startDeepSleep(gpio);
      return;
    case HalGPIO::WakeupReason::AfterFlash:
      // After flashing, just proceed to boot
      LOG_INF("BOOT", "AfterFlash route: continuing boot");
      break;
    case HalGPIO::WakeupReason::Other:
    default:
      LOG_INF("BOOT", "Other wake route: continuing boot");
      break;
  }

  // SD Card Initialization
  // We need 6 open files concurrently when parsing a new chapter
  if (!Storage.begin()) {
    auto description = StrId::STR_SD_START_FAILED;
#ifndef SIMULATOR
    switch (Storage.startupError()) {
      case HalStorage::StartupError::CardNotDetected:
      case HalStorage::StartupError::CardCommunicationFailure:
        description = StrId::STR_SD_NO_RESPONSE;
        break;
      case HalStorage::StartupError::VolumeMountFailed:
        description = StrId::STR_SD_MOUNT_FAILED;
        break;
      default:
        break;
    }
#endif
    LOG_ERR("MAIN", "SD card initialization failed: %s", I18n::getInstance().get(description));
    setupDisplayAndFonts(isSilentReboot, false, useReaderRenderStack);
    activityManager.goToFullScreenMessage(StrId::STR_SD_START_ERROR, description);
    return;
  }
  if (!FilePublication::recoverAtBoot()) LOG_ERR("MAIN", "Interrupted SD transfer needs recovery");
  logBootHeap("storage ready");
  display.startBegin();

  HalSystem::checkPanic();

  if (!PluginBundle::recoverPending()) LOG_ERR("PLUG", "Plugin install recovery pending");
  // I2C light capabilities must be known before settings validate saved gestures.
  // Apply brightness and wake policy only after the saved settings are loaded.
  Frontlight.initializeHardware();
  SETTINGS.loadFromFile();
#if FREEINK_DEVICE_EEGO_A4
  // Up + Down resets EEGO, so every boot must restore touch as the recovery path.
  SETTINGS.disableReaderTouchscreen = 0;
#endif
  pluginevents::refreshSubscriptions();
  Storage.installDateTimeCallback(&SETTINGS.clockUtcOffsetQ);
  // Restore an approximate wall clock on cold boot (RTC-less devices) and track the
  // power era used to correct queued reading-stats timestamps at sync time.
  WallClock::initAtBoot();
  APP_STATE.loadFromFile();
#ifdef SIMULATOR
  prepareSimulatorSmokeState();
#endif
  mirrorWakeShortPressToNvs();
  // Needs SETTINGS for the clock's UTC offset, so it cannot run any earlier.
  BatteryDiagnosticLog::record(BatteryDiagnosticLog::Event::Wake, BoardConfig::ACTIVE.name,
                               sleepSyncBoot ? "SleepSync" : wakeupRouteName(wakeupReason));
  // Battery Use: a sleep sync starts, or the reader sees the device come on. A silent or
  // network restart happens while awake and changes nothing.
  if (sleepSyncBoot) {
    BatteryUsage::record(BatteryUsage::Event::SyncStart);
  } else if (!isSilentReboot) {
    BatteryUsage::record(BatteryUsage::Event::Wake);
  }
  const bool isSleepWake = wakeupReason == HalGPIO::WakeupReason::PowerButton;
  I18N.begin(SETTINGS.languageCode, SETTINGS.languageCacheGeneration);
  HyphenationPackStore::begin();
  // Normal boot store deferral adapted from Sichroteph/YACP commit
  // 20af8aee8d3e1d560456753b08d1f52e5488621f (MIT). Accessors load these
  // stores when Home, reader bookkeeping, or sync actually need them.
  if (!isNetworkResume) {
    Dictionary::isValidDictionary();
  } else {
    // Network sessions load the stores they read before Wi-Fi claims the heap.
    if (snapshotTarget == static_cast<uint32_t>(NetworkBootTarget::KOREADER_SYNC) ||
        snapshotTarget == static_cast<uint32_t>(NetworkBootTarget::KOREADER_AUTH) ||
        snapshotTarget == static_cast<uint32_t>(NetworkBootTarget::FILE_TRANSFER)) {
      KOREADER_STORE.loadFromFile();
    }
    if (snapshotTarget == static_cast<uint32_t>(NetworkBootTarget::BOOKORBIT_SYNC) ||
        snapshotTarget == static_cast<uint32_t>(NetworkBootTarget::BOOKORBIT_SLEEP_SYNC) ||
        snapshotTarget == static_cast<uint32_t>(NetworkBootTarget::BOOKORBIT_DOWNLOAD) ||
        snapshotTarget == static_cast<uint32_t>(NetworkBootTarget::BOOKORBIT_CATALOG) ||
        snapshotTarget == static_cast<uint32_t>(NetworkBootTarget::BOOKORBIT_HOME_REFRESH) ||
        snapshotTarget == static_cast<uint32_t>(NetworkBootTarget::BOOKORBIT_HOME_SHELVES) ||
        snapshotTarget == static_cast<uint32_t>(NetworkBootTarget::FILE_TRANSFER)) {
      BOOKORBIT_STORE.loadFromFile();
    }
  }
  UITheme::getInstance().reload();
  ButtonNavigator::setMappedInputManager(mappedInputManager);
  logBootHeap("boot state ready");
  // Silent restarts are invisible recovery steps, so they always retain the
  // current light state rather than applying wake or schedule policy.
  const bool wasLightOnBeforeSleep =
      isSilentReboot && isValidSilentTarget && hasRestartFrontlight ? restartFrontlightOn : SETTINGS.frontlightOn != 0;
  const bool preserveLightAcrossRestart = FrontlightSchedule::shouldPreserveLightAcrossRestart(isSilentReboot);
  bool restoreLightOn = FrontlightSchedule::shouldRestoreLightOnStart(
      preserveLightAcrossRestart, SETTINGS.frontlightRestoreOnWake != 0, wasLightOnBeforeSleep);
  if (FrontlightSchedule::shouldApplyOnWakeSchedule(preserveLightAcrossRestart, SETTINGS.frontlightRestoreOnWake != 0,
                                                    wasLightOnBeforeSleep) &&
      FrontlightSchedule::hasCompleteWindow(SETTINGS.frontlightScheduleEnabled != 0, SETTINGS.frontlightScheduleStart,
                                            SETTINGS.frontlightScheduleEnd)) {
    uint8_t utcHour = 0;
    uint8_t utcMinute = 0;
    if (halClock.getTime(utcHour, utcMinute)) {
      const uint16_t localTimeOfDay = FrontlightSchedule::localTimeOfDay(utcHour, utcMinute, SETTINGS.clockUtcOffsetQ);
      restoreLightOn = FrontlightSchedule::containsTimeOfDay(SETTINGS.frontlightScheduleStart,
                                                             SETTINGS.frontlightScheduleEnd, localTimeOfDay);
    } else {
      restoreLightOn = false;
    }
  }
  // The sleep sync runs while the device looks asleep; the light went out with it.
  if (sleepSyncBoot) restoreLightOn = false;
  LOG_DBG("LIGHT", "Frontlight boot state: %s (silent=%d)", restoreLightOn ? "on" : "off", isSilentReboot ? 1 : 0);
  Frontlight.begin(SETTINGS.frontlightBrightness, SETTINGS.frontlightWarmth, restoreLightOn);

  if (recoveryFirmwareMode) {
    LOG_INF("MAIN", "Recovery firmware mode (%s + POWER held at boot)",
            (BoardConfig::isX4Pro() || CROSSINK_APP_DEVICE_X4CLASSIC) ? "DOWN" : "UP");
  }

  LOG_DBG("MAIN", "Starting CrossInk version %s", AppVersion::version());
  logMemoryStats("Boot");

  // Resolve the single boot-presentation decision. Skipping the splash also
  // skips the panel-clearing pass and the X3 initial-full-sync arming (see
  // HalDisplay::begin), so the first paint is FAST_REFRESH (~500ms) over the
  // retained frame and input dispatches against a visible UI.
  if (APP_STATE.quickLockResumePending) {
    // A timeout wake starts an unlocked session. Keep this separate from the
    // persisted short Power-button wake policy used before settings load.
    APP_STATE.quickLockResumePending = false;
    APP_STATE.quickLockRestoreFrontlight = false;
    APP_STATE.saveToFile();
  }
  // A boot-screen folder or an explicitly selected BMP opts a reader into
  // seeing its boot image after a power-button wake as well as a cold boot.
  // Without either, retain the fast splashless resume path.
  bool hasBootScreenDirectory = false;
  bool hasPinnedBootScreen = false;
  if (SETTINGS.customBootscreenEnabled && isSleepWake && !APP_STATE.showBootScreen) {
    std::string bootScreenDirectory;
    hasBootScreenDirectory = ImageFolderIndex::resolveBootScreenDirectory(bootScreenDirectory);
    hasPinnedBootScreen = !APP_STATE.favoriteBootImagePath.empty() &&
                          FsHelpers::hasBmpExtension(APP_STATE.favoriteBootImagePath) &&
                          Storage.exists(APP_STATE.favoriteBootImagePath.c_str());
  }
  const bool skipSplashOnWake =
      isSleepWake && !APP_STATE.showBootScreen && !hasBootScreenDirectory && !hasPinnedBootScreen;
  const BootResume resume = isNetworkResume    ? BootResume::Network
                            : isSilentReboot   ? BootResume::Silent
                            : skipSplashOnWake ? BootResume::SplashlessWake
                                               : BootResume::Splash;
  bool isUc8279X3 = false;
#ifndef SIMULATOR
  isUc8279X3 = gpio.deviceIsX3() && BoardConfig::ACTIVE.board == BoardConfig::Board::XteinkX3Uc8279;
#endif
  const bool hasValidSleepFrame = resume == BootResume::SplashlessWake && isUc8279X3 && preflightSleepFrameBuffer();
  const bool shouldRestoreSleepFrame =
      resume == BootResume::SplashlessWake && (isUc8279X3 ? hasValidSleepFrame : Storage.exists(SLEEP_FRAME_FILE));
  bool allowFastInitialReaderRefresh = false;
  bool x4WakeCanFastPaint = false;
  bool x3WakeNeedsRefresh = false;
  // A retained page is useful opening feedback even when a fast refresh is unavailable.
  bool quickResumeFrameVisible = false;

  setupDisplayAndFonts(SleepWakePolicy::shouldInitializeSeamlessly(resume, isUc8279X3, hasValidSleepFrame),
                       resume != BootResume::Network, useReaderRenderStack);
  logBootHeap("display and font resolver ready");

  switch (resume) {
    case BootResume::Silent:
      // Splash skipped: the routing block below picks the target activity; the
      // panel keeps showing the pre-reboot popup until that first paint lands.
      break;
    case BootResume::Network:
      LOG_INF("BOOT", "Minimal network boot ready: target=%lu free=%u maxAlloc=%u",
              static_cast<unsigned long>(snapshotTarget), ESP.getFreeHeap(), ESP.getMaxAllocHeap());
      break;
    case BootResume::SplashlessWake:
      // Like upstream, clean the first Home paint unless a saved frame restores
      // the controller baseline or the recovery below already clears the panel.
      x3WakeNeedsRefresh = gpio.deviceIsX3();
      // One-shot flag: re-arm the splash for the next ordinary boot. Save
      // before any painting so a hang in the blocking paint path can't strand
      // us in a splashless-with-no-frame loop on the next boot.
      APP_STATE.showBootScreen = true;
      APP_STATE.saveToFile();
      if (shouldRestoreSleepFrame && loadSleepFrameBuffer()) {
        quickResumeFrameVisible = true;
        if (gpio.deviceIsX3()) {
          // begin() clears the X3 controller RAM. Restore the saved frame as
          // the baseline for the first reader paint without refreshing the panel.
          renderer.cleanupGrayscaleWithFrameBuffer();
          allowFastInitialReaderRefresh = true;
          x3WakeNeedsRefresh = false;
        }
#ifndef SIMULATOR
        else if (display.restoreVisibleFrame()) {
          // Quick Resume left this exact frame on the glass. Rebuild the panel's
          // old-image plane so the first Home/reader paint only drives changed
          // pixels, including removal of the sleep moon.
          allowFastInitialReaderRefresh = true;
          x4WakeCanFastPaint = true;
        }
#endif
      } else if (isUc8279X3 && hasValidSleepFrame) {
        // The frame passed the size preflight but could not be read after display
        // setup. Do one clean, device-specific recovery rather than painting
        // differentially against an invalid controller baseline.
        LOG_ERR("BOOT", "Quick Resume frame load failed; rebuilding UC8279 X3 display baseline");
        Storage.remove(SLEEP_FRAME_FILE);
        renderer.clearScreen();
        renderer.displayBuffer(HalDisplay::HALF_REFRESH);
        x3WakeNeedsRefresh = false;
      } else if (shouldClearX4WakeGhosting() && SETTINGS.fadingFix != 0) {
        LOG_INF("BOOT", "X4 wake: clearing retained sleep image with half refresh");
        renderer.clearScreen();
        renderer.displayBuffer(HalDisplay::HALF_REFRESH);
        // The explicit HALF refresh above has already established a clean panel
        // baseline, so the reader's first page can use its fast initial cycle
        // instead of repeating the cleanup waveform.
        allowFastInitialReaderRefresh = true;
        x4WakeCanFastPaint = true;
      }
      break;
    case BootResume::Splash:
      activityManager.goToBoot();
      break;
  }

  if (recoveryFirmwareMode) {
    // Skip normal home/reader routing: jump straight into the SD firmware picker.
    activityManager.replaceActivity(
        std::make_unique<SdFirmwareUpdateActivity>(renderer, mappedInputManager, /*recoveryMode=*/true));
  } else if (rebootedFromPanic) {
    // If we rebooted from a panic, go to crash report screen to show the panic info
    activityManager.goToCrashReport();
  } else if (resume == BootResume::Network) {
    bool launched = false;
    switch (static_cast<NetworkBootTarget>(snapshotTarget)) {
      case NetworkBootTarget::OTA: {
        auto otaActivity = makeUniqueNoThrow<OtaUpdateActivity>(renderer, mappedInputManager,
                                                                (snapshotPayload & OTA_PAYLOAD_INSTALL) != 0);
        if (otaActivity) {
          activityManager.replaceActivity(std::move(otaActivity));
          launched = true;
        } else {
          LOG_ERR("MAIN", "OOM: OTA activity after minimal boot (free=%u maxAlloc=%u)", ESP.getFreeHeap(),
                  ESP.getMaxAllocHeap());
        }
        break;
      }
      case NetworkBootTarget::OPDS:
        launched = activityManager.goToOpdsServer(snapshotPayload, true);
        break;
      case NetworkBootTarget::PLUGINS:
        launched = activityManager.goToPlugins(true);
        break;
      case NetworkBootTarget::KOREADER_SYNC:
        launched = startGlobalSyncProgress(true, decodeKOReaderSyncOrientation(snapshotPayload));
        break;
      case NetworkBootTarget::BOOKORBIT_SYNC:
        launched = startGlobalBookOrbitSync(true, snapshotPayload);
        break;
      case NetworkBootTarget::BOOKORBIT_SLEEP_SYNC:
        launched = startBookOrbitSleepSync(snapshotPayload);
        break;
      case NetworkBootTarget::BOOKORBIT_DOWNLOAD:
        launched = activityManager.goToBookOrbitCatalog(/*networkBootReady=*/true, /*resumeDownload=*/true);
        break;
      case NetworkBootTarget::BOOKORBIT_CATALOG:
        launched = activityManager.goToBookOrbitCatalog(/*networkBootReady=*/true);
        break;
      case NetworkBootTarget::BOOKORBIT_HOME_REFRESH: {
        if ((snapshotPayload & BOOKORBIT_HOME_REFRESH_PAYLOAD_LIBRARY_CURRENT) != 0) {
          library::restoreLibraryIndexAfterSleep();
        }
        auto refresh = makeUniqueNoThrow<BookOrbitHomeRefreshActivity>(renderer, mappedInputManager);
        if (refresh) {
          activityManager.replaceActivity(std::move(refresh));
          launched = true;
        } else {
          LOG_ERR("MAIN", "OOM: BookOrbit Home refresh after minimal boot (free=%u maxAlloc=%u)", ESP.getFreeHeap(),
                  ESP.getMaxAllocHeap());
        }
        break;
      }
      case NetworkBootTarget::BOOKORBIT_HOME_SHELVES: {
        auto shelves = makeUniqueNoThrow<BookOrbitSettingsActivity>(
            renderer, mappedInputManager, BookOrbitSettingsActivity::Page::Home, /*networkBoot=*/true);
        if (shelves) {
          activityManager.replaceActivity(std::move(shelves));
          launched = true;
        } else {
          LOG_ERR("MAIN", "OOM: BookOrbit Home shelves after minimal boot (free=%u maxAlloc=%u)", ESP.getFreeHeap(),
                  ESP.getMaxAllocHeap());
        }
        break;
      }
      case NetworkBootTarget::KOREADER_AUTH: {
#if CROSSINK_APP_CAP_KOREADER_SYNC
        const auto mode =
            snapshotPayload == 1 ? KOReaderAuthActivity::Mode::SIGN_UP : KOReaderAuthActivity::Mode::AUTHENTICATE;
        auto authActivity = makeUniqueNoThrow<KOReaderAuthActivity>(renderer, mappedInputManager, mode);
        if (authActivity) {
          activityManager.replaceActivity(std::move(authActivity));
          launched = true;
        } else {
          LOG_ERR("MAIN", "OOM: KOReader auth activity after minimal boot (free=%u maxAlloc=%u)", ESP.getFreeHeap(),
                  ESP.getMaxAllocHeap());
        }
#endif
        break;
      }
      case NetworkBootTarget::FILE_TRANSFER:
        launched = activityManager.resumeFileTransferFromNetworkBoot(snapshotPayload);
        break;
      case NetworkBootTarget::DOWNLOAD_ASSETS: {
        if (!AssetDownloadActivity::validBootPayload(snapshotPayload)) break;
        auto assets = makeUniqueNoThrow<AssetDownloadActivity>(renderer, mappedInputManager, snapshotPayload);
        if (assets) {
          activityManager.replaceActivity(std::move(assets));
          launched = true;
        } else {
          LOG_ERR("MAIN", "OOM: asset downloads after minimal boot");
        }
        break;
      }
      case NetworkBootTarget::MANAGE_FONTS: {
        auto fontsActivity = makeUniqueNoThrow<FontDownloadActivity>(renderer, mappedInputManager);
        if (fontsActivity) {
          activityManager.replaceActivity(std::move(fontsActivity));
          launched = true;
        } else {
          LOG_ERR("MAIN", "OOM: Manage Fonts activity after minimal boot (free=%u maxAlloc=%u)", ESP.getFreeHeap(),
                  ESP.getMaxAllocHeap());
        }
        break;
      }
    }
    if (!launched && sleepSyncBoot) {
      // Nothing could be synced after all: complete the sleep it was postponing.
      LOG_ERR("MAIN", "BookOrbit sleep sync could not start; sleeping");
      completeSleepAfterSleepSync();
    } else if (!launched) {
      LOG_ERR("MAIN", "Minimal network boot target failed; returning home");
      silentRestart();
    }
  } else if (resume == BootResume::Silent && snapshotTarget == SILENT_REBOOT_TARGET_HOME &&
             APP_STATE.pendingOverlayResume.returnsToBookList()) {
    if (APP_STATE.pendingOverlayResume.origin == PendingOverlayOrigin::Library) {
      activityManager.goToLibrary();
    } else {
      activityManager.goToFileBrowser(APP_STATE.pendingOverlayResume.fileBrowserPath);
    }
  } else if (resume == BootResume::Silent && snapshotTarget == SILENT_REBOOT_TARGET_READER &&
             !APP_STATE.openEpubPath.empty()) {
    activityManager.goToReader(APP_STATE.openEpubPath, false, false, cleanImageBaseOnEntry);
  } else if (resume == BootResume::Silent) {
    // target == home (or reader with no open book): land on home — don't fall
    // through to the sleep-wake "resume reader" logic, which fires on stale
    // openEpubPath + lastSleepFromReader from a prior session.
    // X4's HALF refresh is the same single-pass clean transition already used
    // by network screens. Keep X3's existing full refresh behavior unchanged.
    const auto homeRefreshMode = gpio.deviceIsX3() ? HalDisplay::FULL_REFRESH : HalDisplay::HALF_REFRESH;
    activityManager.goHome(HomeMenuItem::NONE, homeRefreshMode);
  } else {
    if (!bootOpensReader()) {
      // Use the first Home paint to clean any retained sleep image without a restored baseline.
      pendingBootRoute.reader = false;
      pendingBootRoute.homeRefreshMode = x3WakeNeedsRefresh || (resume == BootResume::SplashlessWake &&
                                                                shouldClearX4WakeGhosting() && !x4WakeCanFastPaint)
                                             ? HalDisplay::HALF_REFRESH
                                             : HalDisplay::FAST_REFRESH;
    } else {
      pendingBootRoute.reader = true;
      pendingBootRoute.allowFastInitialReaderRefresh = allowFastInitialReaderRefresh;
      pendingBootRoute.quickResumeFrameVisible = quickResumeFrameVisible;
    }
    // The silent and network restarts above, the crash report and the sleep sync never lock.
    startBootRoute();
  }

  // The sleep sync paints nothing: the sleep screen stays on the panel.
  if ((resume == BootResume::Silent || resume == BootResume::Network) && !sleepSyncBoot) {
    // Block until the first paint physically completes. refreshDisplay()
    // waits on the panel BUSY pin so when this returns the user can see the
    // new activity. Without the wait, an edge captured by gpio.update()
    // during boot dispatches against an invisible Home and the default
    // selectorIndex=0 opens the most-recent book.
    activityManager.requestUpdateAndWait();
    // Absorb any button held at this point into currentState as a non-edge:
    // two gpio.update() calls separated by > InputManager's 5ms debounce
    // transition the held bit through lastDebounceTime into currentState
    // without setting pressedEvents, so the first loop()'s own gpio.update()
    // sees state == currentState and emits nothing.
    gpio.update();
    delay(10);
    gpio.update();
  }

#ifndef SIMULATOR
  gpio.startButtonCapture();
#endif
  allowSleepAt = millis() + 2000;
}

#if FREEINK_DEVICE_PICCO
static bool handleSlideSwitch() {
  if (!gpio.hasToggleSwitch() || !piccoSlideSwitch.update(gpio.isToggleSwitchOn())) return false;
  switch (static_cast<CrossPointSettings::SlideSwitchAction>(SETTINGS.slideSwitchAction)) {
    case CrossPointSettings::SlideSwitchAction::Light:
      if (!Frontlight.present()) return false;
      Frontlight.setOn(!Frontlight.isOn());
      SETTINGS.frontlightOn = Frontlight.isOn();
      break;
    case CrossPointSettings::SlideSwitchAction::NightMode:
      SETTINGS.screenInverted = SETTINGS.screenInverted ? 0 : 1;
      break;
    case CrossPointSettings::SlideSwitchAction::TouchControls:
      SETTINGS.disableReaderTouchscreen = SETTINGS.disableReaderTouchscreen ? 0 : 1;
      break;
    case CrossPointSettings::SlideSwitchAction::TiltPageTurn:
      if (!halTiltSensor.isAvailable()) return false;
      SETTINGS.tiltPageTurn = SETTINGS.tiltPageTurn == CrossPointSettings::TILT_OFF ? CrossPointSettings::TILT_ON
                                                                                    : CrossPointSettings::TILT_OFF;
      halTiltSensor.clearPendingEvents();
      break;
    default:
      LOG_ERR("SWITCH", "Unknown slide switch action");
      return false;
  }
  activityManager.persistGlobalSettings();
  activityManager.requestUpdate();
  return true;
}
#endif

// Adapted from Justin Mitchell, CrossPoint #4494. The A4 driver keeps panel
// power on for 500 ms after a completed refresh, regardless of input activity.
static void idleDisplayWhileAwake() {
#if FREEINK_DEVICE_EEGO_A4
  RenderLock lock(RenderLock::Mode::Try);
  if (lock.ownsLock()) display.controllerIdle();
#endif
}

void loop() {
  static unsigned long maxLoopDuration = 0;
  const unsigned long loopStartTime = millis();
  static unsigned long lastMemPrint = 0;

  // The BookOrbit sleep sync runs whole inside its activity's first loop() and ends in
  // deep sleep or in a wake restart. None of the routing below applies to a device the
  // user sees asleep: the wake watcher alone answers Power.
  if (sleepSyncBoot) {
    activityManager.loop();
    return;
  }
  static unsigned long lastActivityTime = millis();
#if CROSSINK_APP_INSTANT_WAKE
  // A sleep a screen asked for (enterDeepSleep()). Under Instant Wake it can come back
  // here awake, on a new screen.
  if (deferredSleep.pending) {
    deferredSleep.pending = false;
    sleepNow(deferredSleep.fromTimeout);
    lastActivityTime = millis();
    return;
  }
#endif
#ifndef SIMULATOR
  // The main task owns calibration. Exclude render-task battery/clock reads
  // during each short SDK step without blocking input behind a busy renderer.
  static bool checkBatteryCapacity = true;
  static bool batteryCalibrationStarted = false;
  if (checkBatteryCapacity) {
    RenderLock lock(RenderLock::Mode::Try);
    if (lock.ownsLock()) {
      checkBatteryCapacity = powerManager.updateBatteryCalibration();
      if (!checkBatteryCapacity && batteryCalibrationStarted) activityManager.requestUpdate();
      batteryCalibrationStarted = checkBatteryCapacity;
    }
  }
#endif

  // Keep release suppression in the mapped-input layer in sync with every
  // hardware input frame. A shortcut may open an activity that never queries
  // the originating button, so its one-shot release guard must still expire.
  mappedInputManager.update();
#ifdef SIMULATOR
  simulatorHomeKeyInput.update();
#endif
  if (activityManager.requiresExclusiveStorageLoop()) {
    // USB Drive owns the USB PHY and raw SD card. Keep the normal serial
    // transfer handler suspended with the other filesystem users.
    activityManager.loop();
    idleDisplayWhileAwake();
#ifdef SIMULATOR
    // Let storage-handoff smoke checks advance while normal app work is paused.
    runSimulatorSmokeTestTick();
#endif
    if (activityManager.preventAutoSleep()) {
      powerManager.setPowerSaving(false);
      delay(10);
    } else {
      // No host is active, so a slower loop is safe. The activity itself times
      // out the raw-storage handoff rather than entering deep sleep detached.
      powerManager.setPowerSaving(true);
      delay(50);
    }
    return;
  }

#if FREEINK_DEVICE_PICCO
  bool slideSwitchChanged = false;
  {
    RenderLock lock(RenderLock::Mode::Try);
    if (lock.ownsLock()) slideSwitchChanged = handleSlideSwitch();
  }
#endif
  if (!buttonShortcutController.isQuickLocked()) {
    halTiltSensor.update(SETTINGS.tiltPageTurn, SETTINGS.tiltPageTurnDirection, SETTINGS.orientation,
                         activityManager.isReaderActivity(), SETTINGS.tiltSensitivity);
  }

  renderer.setFadingFix(SETTINGS.fadingFix && CrossPointSettings::fadingFixSupported());

  // ROM logging works even when Arduino Serial reports no connected listener.
  if ((Serial || FREEINK_LOG_TRANSPORT == FREEINK_LOG_TRANSPORT_ROM_PRINTF) && millis() - lastMemPrint >= 10000) {
    logMemoryStats("Periodic");
    lastMemPrint = millis();
  }

  const auto usbResult = buttonShortcutController.isQuickLocked()
                             ? UsbSerialFileTransfer::ProcessResult::None
                             : UsbSerialFileTransfer::process(activityManager.isHomeActivity());
  if (usbResult == UsbSerialFileTransfer::ProcessResult::ScreenshotRequested) {
    RenderLock lock;
    const uint32_t bufferSize = display.getBufferSize();
    logSerial.printf("SCREENSHOT_START:%d\n", bufferSize);
    uint8_t* buf = display.getFrameBuffer();
    logSerial.write(buf, bufferSize);
    logSerial.printf("SCREENSHOT_END\n");
  }

  // Notify the active activity before global shortcut and gesture routes consume
  // the input and skip its loop() for this frame.
  const bool userInputReceived = gpio.wasAnyPressed() || gpio.wasAnyReleased()
#if CROSSINK_APP_CAP_TOUCH
                                 || gpio.wasTouchActivity()
#endif
#if FREEINK_DEVICE_PICCO
                                 || slideSwitchChanged
#endif
                                 || halTiltSensor.hadActivity();
  // Match upstream after all input sources have been sampled, before shortcut returns.
  idleDisplayWhileAwake();

  // Check for any user activity (button press or release) or active background work
  const bool transitionWasAborted = storageTransitionAborted.exchange(false, std::memory_order_relaxed);
  if (userInputReceived || activityManager.preventAutoSleep() || transitionWasAborted ||
      usbResult == UsbSerialFileTransfer::ProcessResult::SyncActivity) {
    lastActivityTime = millis();         // Reset inactivity timer
    powerManager.setPowerSaving(false);  // Restore normal CPU frequency on user activity
  }
  if (userInputReceived) {
    activityManager.notifyUserInput();
#if CROSSINK_APP_HOME_WIFI
    HomeWifi::onUserInput();
#endif
  }

  // Let wake continue as soon as its hold has been verified. The release can
  // arrive after setup, so consume that one input frame rather than making it
  // a page turn, refresh, or other short power-button action.
  if (wakePowerReleasePending && !gpio.isPressed(HalGPIO::BTN_POWER)) {
    wakePowerReleasePending = false;
    return;
  }

  const bool modalOwnsInput = activityManager.blocksGlobalInput();

  // Keep Power + Down screenshot-only. The configurable chord below uses Up,
  // so it cannot replace or double-fire this one. The controller consumes both
  // release orders even when an open modal blocks the screenshot itself.
  const bool screenshotActionBlocked = modalOwnsInput || buttonShortcutController.isQuickLocked();
  const auto screenshotChordResult = buttonShortcutController.updatePowerDown(
      gpio.isPressed(HalGPIO::BTN_POWER), gpio.isPressed(HalGPIO::BTN_DOWN), screenshotActionBlocked);
  if (screenshotChordResult.event == ButtonShortcutController::Event::Screenshot) {
    RenderLock lock;
    ScreenshotUtil::takeScreenshot(renderer);
  }
  if (screenshotChordResult.consumeInput) {
    return;
  }

#if !FREEINK_DEVICE_EEGO_A4
  const bool touchscreenEscapeHatch = !modalOwnsInput && !buttonShortcutController.isQuickLocked() && gpio.hasTouch() &&
                                      SETTINGS.disableReaderTouchscreen &&
                                      (activityManager.isReaderActivity() || deviceUsesGlobalTouchscreenLock());
  const auto sideButtonShortcutResult = buttonShortcutController.updateUpDown(
      mappedInputManager.buttonSampleTime(), gpio.isPressed(HalGPIO::BTN_UP), gpio.isPressed(HalGPIO::BTN_DOWN),
      configuredSideButtonChordAction(), touchscreenEscapeHatch, modalOwnsInput);
  if (dispatchButtonShortcut(sideButtonShortcutResult) || sideButtonShortcutResult.consumeInput) {
    lastActivityTime = millis();
    return;
  }
#endif

  const bool powerPressed = gpio.isPressed(HalGPIO::BTN_POWER);
  const bool chordButtonPressed = gpio.isPressed(HalGPIO::BTN_UP);
  const bool shortPowerRelease = gpio.wasReleased(HalGPIO::BTN_POWER) &&
                                 gpio.getPowerButtonHeldTime() < SETTINGS.getPowerButtonLongPressDuration();
  const bool quickLockOnShortPower =
      shortPowerRelease && SETTINGS.shortPwrBtn == CrossPointSettings::SHORT_PWRBTN::QUICK_LOCK;
  const auto shortcutResult = buttonShortcutController.update(
      mappedInputManager.buttonSampleTime(), powerPressed, chordButtonPressed, shortPowerRelease, quickLockOnShortPower,
      configuredChordAction(), modalOwnsInput);
  if (dispatchButtonShortcut(shortcutResult)) {
    lastActivityTime = millis();
    return;
  }

  if (buttonShortcutController.isQuickLocked()) {
#ifdef SIMULATOR
    // Let this regression inject the slide-switch touch lock while Quick Lock
    // is active; ordinary smoke scenarios still wait for unlocked input.
    if (std::getenv("CROSSINK_SIMULATOR_SMOKE_QUICK_LOCK_TOUCH_RECOVERY")) runSimulatorSmokeTestTick();
#endif
    const bool longPowerPressed =
        powerPressed && gpio.getPowerButtonHeldTime() >= SETTINGS.getPowerButtonLongPressDuration();
    if (buttonShortcutController.tryUnlockLongPower(mappedInputManager.buttonSampleTime(), longPowerPressed)) {
      notifyQuickLockChanged();
      lastActivityTime = millis();
      return;
    }
    if (buttonShortcutController.tryUnlockSide(
            mappedInputManager.buttonSampleTime(), mappedInputManager.isPressed(MappedInputManager::Button::Up),
            mappedInputManager.wasPressed(MappedInputManager::Button::Up),
            mappedInputManager.wasReleased(MappedInputManager::Button::Up),
            SETTINGS.sideButtonUpLong != CrossPointSettings::IGNORE,
            mappedInputManager.isPressed(MappedInputManager::Button::Down),
            mappedInputManager.wasPressed(MappedInputManager::Button::Down),
            mappedInputManager.wasReleased(MappedInputManager::Button::Down),
            SETTINGS.sideButtonDownLong != CrossPointSettings::IGNORE, ReaderUtils::SKIP_HOLD_MS)) {
      notifyQuickLockChanged();
      lastActivityTime = millis();
      return;
    }
    if (buttonShortcutController.tryUnlockFront(
            mappedInputManager.buttonSampleTime(), mappedInputManager.isPressed(MappedInputManager::Button::Left),
            mappedInputManager.wasPressed(MappedInputManager::Button::Left),
            mappedInputManager.wasReleased(MappedInputManager::Button::Left),
            mappedInputManager.isPressed(MappedInputManager::Button::Right),
            mappedInputManager.wasPressed(MappedInputManager::Button::Right),
            mappedInputManager.wasReleased(MappedInputManager::Button::Right), ReaderUtils::SKIP_HOLD_MS)) {
      mappedInputManager.suppressNextFrontRelease(MappedInputManager::Button::Left);
      mappedInputManager.suppressNextFrontRelease(MappedInputManager::Button::Right);
      notifyQuickLockChanged();
      lastActivityTime = millis();
      return;
    }
    if (handleX4ProHomeKeyQuickLockUnlock()) {
      lastActivityTime = millis();
      return;
    }
    if (activityManager.handleQuickLockUnlock(buttonShortcutController.quickLockTrigger())) {
      lastActivityTime = millis();
      return;
    }
    const unsigned long sleepTimeoutMs = SETTINGS.getSleepTimeoutMs();
    if (sleepTimeoutMs > 0 && buttonShortcutController.shouldQuickLockSleep(millis(), sleepTimeoutMs)) {
      LOG_DBG("SLP", "Quick Lock timeout triggered after %lu ms", sleepTimeoutMs);
      APP_STATE.quickLockResumePending = true;
      sleepNow(true);
      // The simulator's deep sleep returns, unlike hardware. Keep its next
      // test loop from treating the marker as a real reboot resume.
#ifdef SIMULATOR
      APP_STATE.quickLockResumePending = false;
#endif
      lastActivityTime = millis();
    }
    mappedInputManager.clearInjectedReleases();
    return;
  }

  // The entire chord is consumed until both buttons are released, so the
  // Power release cannot also run its ordinary short-press action.
  if (shortcutResult.consumeInput) return;

#ifdef SIMULATOR
  if (gpio.consumeSimulatorSleepRequest()) {
    sleepNow(false);
    lastActivityTime = millis();
    return;
  }
#endif
  // Home-key taps are consumed until their single- or double-tap action is
  // known.
  if (handleX4ProHomeKeyShortcuts()) {
    // Simulator Home-key events bypass HalGPIO's raw touch activity signal.
    activityManager.notifyUserInput();
    return;
  }

  const unsigned long sleepTimeoutMs = SETTINGS.getSleepTimeoutMs();
  if (sleepTimeoutMs > 0 && millis() - lastActivityTime >= sleepTimeoutMs) {
    LOG_DBG("SLP", "Auto-sleep triggered after %lu ms of inactivity", sleepTimeoutMs);
    sleepNow(true);
    // Reached after an Instant Wake, and in the simulator, whose deep sleep returns:
    // reset the timer so the main loop does not immediately re-trigger auto-sleep.
    lastActivityTime = millis();
    return;
  }

  // Do not feed the wake gesture into getPowerButtonAction(). In particular,
  // the release edge can otherwise run the configured short/long Power action
  // in the same loop that arms the post-wake guard.
  if (!powerButtonReleasedSinceWake) {
    if (!gpio.isPressed(HalGPIO::BTN_POWER)) {
      powerButtonReleasedSinceWake = true;
    }
  } else if (millis() >= allowSleepAt) {
    const auto powerAction = getPowerButtonAction();
    if (powerAction == CrossPointSettings::SHORT_PWRBTN::QUICK_LOCK) {
      const bool longPower = gpio.getPowerButtonHeldTime() >= SETTINGS.getPowerButtonLongPressDuration();
      if (handleGlobalPowerButtonAction(powerAction,
                                        longPower ? QuickLockTrigger::LongPower : QuickLockTrigger::ShortPower)) {
        lastActivityTime = millis();
        return;
      }
    } else if (dispatchShortcutAction(powerAction)) {
      lastActivityTime = millis();
      return;
    }
  }

  // Refresh the battery icon when USB is plugged or unplugged.
  // Placed after sleep guards so we never queue a render that won't be processed.
  if (gpio.wasUsbStateChanged()) {
    activityManager.requestUpdate();
  }

  // While on external power the percent climbs with no user interaction to
  // repaint it (gauge boards like the X4 Pro report SoC continuously), so poll
  // for a change once a minute. Off-charger the percent moves too slowly to
  // justify unsolicited e-ink refreshes.
#ifdef SIMULATOR
  const bool usbConnected = gpio.isUsbConnected();
#else
  const bool usbConnected = gpio.isUsbConnectedCached();
#endif
  if (usbConnected) {
    static unsigned long lastBatteryPollTime = 0UL;
    static uint16_t lastBatteryPercent = 0xFFFF;
    if (millis() - lastBatteryPollTime >= 60000UL) {
      lastBatteryPollTime = millis();
      const uint16_t percent = powerManager.getBatteryPercentage();
      if (lastBatteryPercent != 0xFFFF && percent != lastBatteryPercent) {
        activityManager.requestUpdate();
      }
      lastBatteryPercent = percent;
#if FREEINK_DEVICE_PICCO && CROSSINK_BATTERY_DIAG_LOG
      BatteryDiagnosticLog::pollChargeComplete(BoardConfig::ACTIVE.name);
#endif
    }
#if FREEINK_DEVICE_PICCO && CROSSINK_BATTERY_DIAG_LOG
  } else {
    BatteryDiagnosticLog::noteUsbDisconnected();
#endif
  }

  // Background delivery must not hold up text entry or wait for a screen
  // refresh after input was sampled: a stale touch-down can become a false hold.
  if (!activityManager.isReaderActivity() && !activityManager.hasActivityNamed("KeyboardEntry")) {
    RenderLock lock(RenderLock::Mode::Try);
    if (lock.ownsLock()) pluginevents::pollOnline();
  }
  const unsigned long activityStartTime = millis();
  activityManager.loop();
#if CROSSINK_APP_CAP_TOUCH
  // A delayed Home event is valid for this activity dispatch only. If an
  // unrelated gesture took priority, do not carry it into the next activity.
  mappedInputManager.clearDeferredHomeGesture();
#endif
  const unsigned long activityDuration = millis() - activityStartTime;
  // A blocking activity (for example an OPDS download) is not idle time.
  lastActivityTime += activityDuration;
#if CROSSINK_APP_HOME_WIFI
  // After the activity's own work, so a screen change this pass is already applied.
  HomeWifi::tick();
#endif

#ifdef SIMULATOR
  runSimulatorSmokeTestTick();
#endif

  const unsigned long loopDuration = millis() - loopStartTime;
  if (loopDuration > maxLoopDuration) {
    maxLoopDuration = loopDuration;
    if (maxLoopDuration > 50) {
      LOG_DBG("LOOP", "New max loop duration: %lu ms (activity: %lu ms)", maxLoopDuration, activityDuration);
      (void)activityDuration;
    }
  }

  // Add delay at the end of the loop to prevent tight spinning
  // When an activity requests skip loop delay (e.g., webserver running), use yield() for faster response
  // Otherwise, use longer delay to save power
  const auto waitForInput = [](const uint32_t timeoutMs) {
#ifdef SIMULATOR
    delay(timeoutMs);
#else
    // Wake before decoding/debouncing input, without raising the idle clock
    // or running the whole main loop more often while the device is untouched.
    if (gpio.waitForInput(timeoutMs)) powerManager.setPowerSaving(false);
#endif
  };
  const uint8_t inputPollDelayMs = activityManager.inputPollDelayMs();
  bool skipLoopDelay = false;
  {
    // Reader scheduling inspects state also owned by the render task. Never wait
    // here: the input loop must stay available while a page is being rendered.
    RenderLock lock(RenderLock::Mode::Try);
    if (!lock.ownsLock()) {
      // Continue polling at the activity's rate while its screen is drawn.
      waitForInput(inputPollDelayMs);
      return;
    }
    skipLoopDelay = activityManager.skipLoopDelay();
  }
  if (skipLoopDelay) {
    powerManager.setPowerSaving(false);  // Make sure we're at full performance when skipLoopDelay is requested
    yield();                             // Give FreeRTOS a chance to run tasks, but return immediately
  } else {
    // Performance Mode (on by default) keeps full speed and the activity's polling rate.
    if (!SETTINGS.performanceMode && millis() - lastActivityTime >= HalPowerManager::IDLE_POWER_SAVING_MS) {
      // If we've been inactive for a while, increase the delay to save power
      powerManager.setPowerSaving(true);  // Lower CPU frequency after extended inactivity
      waitForInput(50);
    } else {
      // Short delay to prevent tight loop while still being responsive
      waitForInput(inputPollDelayMs);
    }
  }
}
