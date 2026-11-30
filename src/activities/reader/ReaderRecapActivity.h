#pragma once

#include <cstdint>
#include <string>

#include "activities/Activity.h"

// The "Previously…" card (see ReaderRecap.h): the chapter, how long the book was away
// and the last lines read, on a full screen of its own. Any button goes back to the page.
class ReaderRecapActivity final : public Activity {
 public:
  ReaderRecapActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string chapterTitle, bool awayKnown,
                      uint32_t awayDays, std::string lastLines)
      : Activity("ReaderRecap", renderer, mappedInput),
        chapterTitle(std::move(chapterTitle)),
        lastLines(std::move(lastLines)),
        awayDays(awayDays),
        awayKnown(awayKnown) {}

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool isReaderActivity() const override { return true; }
  bool allowPowerAsConfirmInReaderMode() const override { return true; }

 private:
  std::string chapterTitle;
  std::string lastLines;
  uint32_t awayDays = 0;
  bool awayKnown = false;
};
