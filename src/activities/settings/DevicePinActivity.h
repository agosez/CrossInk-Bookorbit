#pragma once

#include <cstdint>

#include "DevicePinStore.h"
#include "activities/Activity.h"

// The Device PIN screen: four boxes of one digit each. Up or Right raises the digit in the
// current box, Down or Left lowers it, Confirm moves to the next box or submits from the
// last, and Back steps back a box.
//
//  - Unlock: the lock on boot and wake. Back never leaves it; the right PIN runs the boot
//    route the lock postponed (finishBootRoute() in main.cpp).
//  - Verify: the current PIN, asked before Settings changes or removes it. Back from the
//    first box cancels.
//  - SetNew: a new PIN typed twice, saved when both agree. Back from the first box cancels.
//
// Five wrong tries in a row lock entry for 30 seconds and point to the file to delete.
class DevicePinActivity final : public Activity {
 public:
  enum class Mode : uint8_t { Unlock, Verify, SetNew };

  DevicePinActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, Mode mode)
      : Activity("DevicePin", renderer, mappedInput), mode(mode) {}

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool isDeviceLock() const override { return mode == Mode::Unlock; }
  bool blocksGlobalInput() const override { return mode == Mode::Unlock; }
  bool allowGlobalHomeGesture() const override { return mode != Mode::Unlock; }
  bool allowFrontlightPanelGesture() const override { return mode != Mode::Unlock; }

 private:
  enum class Message : uint8_t { None, Wrong, Mismatch };

  void adjustDigit(int delta);
  void submit();
  void resetEntry();
  bool waiting() const;

  Mode mode;
  uint8_t digits[DevicePinStore::PIN_LENGTH] = {};
  // The first entry of a new PIN while it is typed again.
  uint8_t firstEntry[DevicePinStore::PIN_LENGTH] = {};
  uint8_t box = 0;
  bool confirming = false;
  Message message = Message::None;
  // Shown while the 30-second wait runs; cleared by loop() when it ends.
  bool showingWait = false;
  bool firstPaint = true;
};
