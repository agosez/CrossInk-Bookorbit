#pragma once

#include <string>

#include "activities/Activity.h"
#include "components/OptionPopup.h"
#include "network/UpdateNotice.h"

// The update popup over Home (spec Phase N3): the sleep sync found a newer build of Joy's
// firmware. Download restarts into the updater, which installs it without asking again;
// Later (or Back) closes it. Either way it never shows again for this build.
class UpdateNoticeActivity final : public Activity {
  UpdateNotice::Notice notice;
  OptionPopup popup;

  void download();
  void later();

 public:
  UpdateNoticeActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, UpdateNotice::Notice notice)
      : Activity("UpdateNotice", renderer, mappedInput), notice(std::move(notice)) {}
  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;
};
