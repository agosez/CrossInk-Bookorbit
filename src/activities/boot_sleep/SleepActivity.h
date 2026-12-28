#pragma once
#include <cstdint>
#include <string>
#include <utility>

#include "ChargingBookPreparation.h"
#include "activities/Activity.h"

class Bitmap;

// The BookOrbit sleep sync draws the sleep screen twice: before the sync, and again once
// it is over, because the screen loses contrast while the sync runs behind it. The first
// pass records what the second needs to come out the same: the random image it picked,
// and the screen a Page Overlay was drawn over. The second pass has no popup.
enum class SleepScreenPass : uint8_t { Normal, RecordForRedraw, Redraw };

class SleepActivity final : public Activity {
 public:
  explicit SleepActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, bool canSnapshotOverlayBackground,
                         std::string currentBookPath = {}, bool fromTimeout = false,
                         GfxRenderer::Orientation sleepPopupOrientation = GfxRenderer::Orientation::Portrait,
                         bool preserveSleepFrame = false, SleepScreenPass pass = SleepScreenPass::Normal)
      : Activity("Sleep", renderer, mappedInput),
        canSnapshotOverlayBackground(canSnapshotOverlayBackground),
        currentBookPath(std::move(currentBookPath)),
        fromTimeout(fromTimeout),
        sleepPopupOrientation(sleepPopupOrientation),
        preserveSleepFrame(preserveSleepFrame),
        pass(pass) {}
  void onEnter() override;
  void showSleepPopup();
  void paintSleepScreen();
  bool needsPreparationSnapshot() const;
  void finishChargingScreen(bool showedIndicator) { cleanPreparationFrame = showedIndicator; }
  void setChargingPreparation(ChargingBookPreparation* job) { preparation = job; }
  void discardSavedBackground() {
    quickResumeBackgroundAvailable = false;
    overlayBackgroundAvailable = false;
  }
  void render(RenderLock&&) override {
    if (preparation) preparation->render(renderer, preserveSleepFrame ? nullptr : this);
  }
  // Whether this screen is independent of the outgoing activity's saves.
  bool rendersBeforeExit() const;
  bool hasMonochromeFrame() const { return monochromeFrame; }

 private:
  bool rendersQuickResume() const;
  void recordOverlayBackground() const;
  void recordRandomImage() const;
  void loadRedrawRecord();
#ifdef SIMULATOR
  friend struct UpstreamFeatureSmokeTest;
#endif
  mutable std::string preparationArtwork;          // Reuse a shuffled image for the final sleep frame.
  ChargingBookPreparation* preparation = nullptr;  // Borrowed only while goToSleep waits.
  void drawIndexingLabel() const;
  void displayMonochromeSleepScreen() const;
  void copySleepGrayPlane() const;
  void renderDefaultSleepScreen() const;
  void renderCustomSleepScreen() const;
  bool renderCustomSleepBmp(const std::string& path) const;
  void renderCoverSleepScreen() const;
  void renderReadingStatsSleepScreen() const;
  void renderMinimalSleepScreen() const;
  void renderMinimalStatsSleepScreen() const;
  void renderDashboardSleepScreen() const;
  struct BitmapPlacement {
    int x, y, width, height;
    float cropX, cropY;
  };
  BitmapPlacement prepareSleepBitmap(Bitmap& bitmap) const;
  bool drawSleepBitmap(Bitmap& bitmap, const BitmapPlacement& placement) const;
  bool renderBitmapSleepScreen(Bitmap& bitmap) const;
  void renderLastScreenSleepScreen() const;
  void renderBlankSleepScreen() const;
  void renderOverlaySleepScreen(Bitmap* cover = nullptr) const;
  mutable bool monochromeFrame = false;
  bool canSnapshotOverlayBackground = false;
  // Redraw only: the recorded overlay background is already in the frame buffer.
  bool overlayBackgroundLoaded = false;
  bool overlayBackgroundAvailable = false;
  bool quickResumeBackgroundAvailable = true;
  bool sleepPopupShown = false;
  bool cleanPreparationFrame = false;
  std::string currentBookPath;
  bool fromTimeout = false;
  GfxRenderer::Orientation sleepPopupOrientation = GfxRenderer::Orientation::Portrait;
  bool preserveSleepFrame;
  SleepScreenPass pass = SleepScreenPass::Normal;
};
