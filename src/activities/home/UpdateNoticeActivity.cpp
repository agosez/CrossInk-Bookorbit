#include "UpdateNoticeActivity.h"

#include "AppCapabilities.h"

#if CROSSINK_APP_SLEEP_UPDATE_CHECK

#include <I18n.h>
#include <Logging.h>

#include <cstdio>
#include <cstring>
#include <string>

#include "SilentRestart.h"

void UpdateNoticeActivity::onEnter() {
  Activity::onEnter();
  // Shown is enough: a popup that came up once never comes back for this build, whatever
  // happens to the answer (a failed download, the battery running out).
  if (!UpdateNotice::markShown(notice)) LOG_ERR("UPD", "Update popup: could not record it as shown");
  LOG_INF("UPD", "Update popup shown for %s", notice.tag.c_str());

  const std::string build = UpdateNotice::buildLabel(notice);
  char body[160];
  snprintf(body, sizeof(body), tr(STR_UPDATE_NOTICE_BUILD_FORMAT), build.c_str());
  // The popup copies its title.
  std::string message;
  message.reserve(strlen(tr(STR_NEW_UPDATE)) + 1 + strlen(body));
  message = tr(STR_NEW_UPDATE);
  message += ' ';
  message += body;

  const char* options[] = {tr(STR_DOWNLOAD), tr(STR_LATER)};
  popup.show(message.c_str(), options, 2, 0, [this](const int index) {
    if (index == 0) {
      download();
    } else {
      later();
    }
  });
  popup.setPrimaryOptionIndex(0);
  requestUpdate(true);
}

void UpdateNoticeActivity::download() {
  LOG_INF("UPD", "Update popup: Download %s", notice.tag.c_str());
  if (!silentRestartToNetwork(NetworkBootTarget::OTA, OTA_PAYLOAD_INSTALL)) {
    LOG_ERR("UPD", "Update popup: could not restart into the updater");
    finish();
  }
}

void UpdateNoticeActivity::later() {
  LOG_INF("UPD", "Update popup: Later");
  finish();
}

void UpdateNoticeActivity::render(RenderLock&&) { popup.processRender(renderer, mappedInput); }

void UpdateNoticeActivity::loop() {
  if (popup.handleInput(mappedInput, [this] { requestUpdate(); })) return;
  // Closed without a choice (Back): the same as Later.
  later();
}

#endif  // CROSSINK_APP_SLEEP_UPDATE_CHECK
