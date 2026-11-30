#pragma once

#include "activities/Activity.h"
#include "util/BatteryUsage.h"

// Settings > System > Device > Battery Use: the drain asleep (per day), awake (per hour)
// and per sleep sync, from the intervals BatteryUsage keeps. Read once on entry.
class BatteryUseActivity final : public Activity {
 public:
  BatteryUseActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("BatteryUse", renderer, mappedInput) {}

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;

 private:
  BatteryUsage::Summary summary;
};
