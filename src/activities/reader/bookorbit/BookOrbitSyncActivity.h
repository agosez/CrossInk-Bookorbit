#pragma once

#include <optional>
#include <string>

#include "BookOrbitSyncEngine.h"
#include "activities/Activity.h"

struct Rect;
struct ThemeMetrics;

/**
 * Activity for syncing reading progress with a BookOrbit server.
 *
 * Mirrors KOReaderSyncActivity's flow exactly (see that file for the detailed
 * rationale); the only protocol difference is the BookOrbit-specific client/store
 * and that BookOrbit always identifies documents by the binary partial-MD5 hash.
 *
 * Flow:
 * 1. Connect to WiFi (if not connected)
 * 2. Run the sync's network steps (BookOrbitSyncEngine): hash, remote progress, then the
 *    reading stats, highlights and bookmarks on the same session
 * 3. Show comparison and options (Apply/Upload), or let smart sync decide
 * 4. Apply or upload progress
 */
class BookOrbitSyncActivity final : public Activity, private BookOrbitSyncEngine::Host {
 public:
  explicit BookOrbitSyncActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const std::string& epubPath,
                                 int currentSpineIndex, int currentPage, int totalPagesInSpine,
                                 KOReaderPosition localKoPos, std::string localChapterName,
                                 std::optional<uint16_t> currentParagraphIndex = std::nullopt, bool networkBoot = false,
                                 uint8_t readerOrientation = CrossPointSettings::ORIENTATION_COUNT,
                                 bool sleepSync = false);

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override { return state == CONNECTING || state == SYNCING; }
  bool isReaderActivity() const override { return true; }
  bool allowPowerAsConfirmInReaderMode() const override { return true; }
  // No gesture may act on a device the user sees asleep.
  bool blocksGlobalInput() const override { return sleepSync; }

  // Under the BookOrbit theme a manual sync also refreshes the Home, as the sleep sync does:
  // BookOrbitHomeRefreshActivity joins Wi-Fi, runs this one as its child, then refreshes the
  // Home on the same connection and decides where the device goes. Wi-Fi is up when this sync
  // starts and stays up when it ends, and its end hands back to that activity.
  void runInsideHomeSync() { inHomeSync = true; }
  // The orientation the sync's screens use: the reader's, when the sync came from a book shown
  // in its own orientation.
  uint8_t screenOrientation() const;

 private:
  // The integration harness reads these values from the logs (test/integration/harness/sim.py): keep the order.
  enum State {
    WIFI_SELECTION,
    CONNECTING,
    SYNCING,
    SHOWING_RESULT,
    UPLOADING,
    UPLOAD_COMPLETE,
    NO_REMOTE_PROGRESS,
    SYNC_FAILED,
    NO_CREDENTIALS,
    SYNC_COMPLETE,
    // The server knows the book but not this copy of it (positionIncompatible): offered once
    // the sync is over, on the way back to the book.
    UPDATE_OFFER
  };

  using Outcome = BookOrbitSyncEngine::Outcome;

  std::string localChapterName;
  std::optional<uint16_t> currentParagraphIndex;

  // True when this instance was created by the minimal network-boot resume (see
  // NetworkBootTarget::BOOKORBIT_SYNC); onEnter() then proceeds instead of restarting.
  bool networkBoot = false;
  // The reader can use a book-specific orientation that its teardown restores before
  // this activity gets control. Keep that one value through the lightweight network
  // reboot so every sync screen matches the book. (Mirrors KOReaderSyncActivity.)
  uint8_t readerOrientation = CrossPointSettings::ORIENTATION_COUNT;

  // The sync that runs behind the sleep screen (NetworkBootTarget::BOOKORBIT_SLEEP_SYNC).
  // Nothing is drawn, so the sleep screen stays on the panel; the whole attempt runs
  // inside the first loop() and ends in deep sleep. With nobody there to answer the choice
  // screen, progress follows smart sync's rules and is left alone when they cannot
  // decide. Power is the only input: the press that would wake the device cancels it.
  bool sleepSync = false;
  void runSleepSync();
  // Abandons the sleep sync for a wake press: the device reboots.
  void wake();

  BookOrbitSyncEngine engine;

  // See runInsideHomeSync(). The sync starts from the first loop(), where its steps can be drawn.
  bool inHomeSync = false;
  bool startPending = false;
  uint8_t screenOrientation(bool& fromReader) const;

  State state = WIFI_SELECTION;
  std::string statusMessage;

  // Progress of the phase under way (reading sessions, then highlights), drawn under
  // the status message (see BookOrbitSyncReporter). 0 total = no bar.
  size_t progressDone = 0;
  size_t progressTotal = 0;
  // A summary's lines under its title (the status message), in place of the count and bar.
  std::string summaryLines[2];

  // Selection in result screen (0=Apply, 1=Upload)
  int selectedOption = 0;

  // Smart sync leaves its terminal screens on their own: set when an automatic
  // outcome lands, checked in loop(). 0 = no auto return armed.
  unsigned long autoReturnAt = 0;
  static constexpr unsigned long AUTO_RETURN_DELAY_MS = 1200;
  bool smartSyncEnabled() const;
  void markAutoReturn();

  // See KOReaderSyncActivity for why this tracking exists (esp_wifi_stop() during
  // performUpload() makes WiFi.getMode() unreliable for the onExit() decision).
  bool wifiActivated = false;
  bool lockInitialConfirmRelease = false;
  bool touchOverrideActive = false;

  void onWifiSelectionComplete(bool success);
  // The screen an outcome of the engine leads to.
  void showOutcome(Outcome outcome);

  void setStatus(const char* message);
  void fail(const char* message);

  // BookOrbitSyncEngine::Host.
  void beginPhase(const char* status, size_t total) override;
  void reportProgress(size_t done, size_t total) override;
  void endPhase() override;
  bool wakeRequested() const override;
  void showStatus(const char* message) override;
  bool showStatusNow(const char* message) override;
  bool showUploadNow() override;
  void showSummary(const char* title, const char* line1, const char* line2) override;
  // Wi-Fi goes down with this sync, unless the Home refresh follows on the same connection.
  void releaseNetwork() override;

  // The title band, whose height differs on touch devices: content below it
  // starts from this rect, never from metrics.headerHeight.
  Rect headerBandRect() const;
  void renderResult(const Rect& screen, const ThemeMetrics& metrics, int top);
  void drawHints(const char* confirm = "", const char* up = "", const char* down = "");
  void handleResultInput(bool backRequested);
  void handleNoRemoteProgressInput(bool backRequested);

  // See BookOrbitSyncEngine::documentIncompatible().
  bool updateOffered = false;
  // Shows the offer and returns true, once per sync; false lets the sync end.
  bool offerBookUpdate();
  void startBookUpdate();
  void handleUpdateOfferInput(bool backRequested);

  bool consumeInitialConfirmRelease();
  void returnToReader();
};
