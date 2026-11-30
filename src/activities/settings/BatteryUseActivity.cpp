#include "BatteryUseActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>

#include <cstdio>

#include "MappedInputManager.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace {
// Below these, a rate is mostly rounding: the battery reads in whole percents.
constexpr uint32_t MIN_ASLEEP_SECONDS = 6u * 60u * 60u;
constexpr uint32_t MIN_AWAKE_SECONDS = 30u * 60u;
constexpr int SIDE_MARGIN = 24;

// value/divisor with one decimal, scaled by scale, as "tenths".
uint32_t rateTenths(const uint32_t drop, const uint32_t divisor, const uint32_t scale) {
  if (divisor == 0) return 0;
  return static_cast<uint32_t>((static_cast<uint64_t>(drop) * scale * 10u + divisor / 2u) / divisor);
}
}  // namespace

void BatteryUseActivity::onEnter() {
  Activity::onEnter();
  renderer.setOrientation(GfxRenderer::Orientation::Portrait);
  if (!BatteryUsage::summarize(summary)) summary = BatteryUsage::Summary{};
  LOG_INF("BATUSE", "Battery Use: asleep %lus -%lu%%, awake %lus -%lu%%, %lu syncs -%lu%%",
          static_cast<unsigned long>(summary.asleepSeconds), static_cast<unsigned long>(summary.asleepDrop),
          static_cast<unsigned long>(summary.awakeSeconds), static_cast<unsigned long>(summary.awakeDrop),
          static_cast<unsigned long>(summary.syncCount), static_cast<unsigned long>(summary.syncDrop));
  requestUpdate();
}

void BatteryUseActivity::loop() {
  if (TouchHeaderBackButton::wasTapped(mappedInput, renderer) ||
      mappedInput.wasReleased(MappedInputManager::Button::Back) ||
      mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    finish();
  }
}

void BatteryUseActivity::render(RenderLock&&) {
  renderer.clearScreen();
  const Rect header = TouchHeaderBackButton::headerRect(renderer, mappedInput);
  if (mappedInput.hasTouchHardware()) {
    TouchHeaderBackButton::draw(renderer, header, tr(STR_BATTERY_USE), false);
  } else {
    GUI.drawHeader(renderer, header, tr(STR_BATTERY_USE));
  }

  const int width = renderer.getScreenWidth() - 2 * SIDE_MARGIN;
  int y = header.y + header.height + 30;
  const auto drawBlock = [&](const char* label, const bool enough, const char* rateFormat, const uint32_t tenths,
                             const char* measuredFormat, const uint32_t measured) {
    renderer.drawText(UI_10_FONT_ID, SIDE_MARGIN, y, label, true, EpdFontFamily::BOLD);
    y += renderer.getLineHeight(UI_10_FONT_ID) + 6;
    char text[64];
    if (enough) {
      snprintf(text, sizeof(text), rateFormat, static_cast<unsigned>(tenths / 10u),
               static_cast<unsigned>(tenths % 10u));
    } else {
      snprintf(text, sizeof(text), "%s", tr(STR_BATTERY_NOT_ENOUGH_DATA));
    }
    renderer.drawText(UI_12_FONT_ID, SIDE_MARGIN, y, renderer.truncatedText(UI_12_FONT_ID, text, width).c_str(), true,
                      EpdFontFamily::BOLD);
    y += renderer.getLineHeight(UI_12_FONT_ID) + 4;
    if (measured > 0) {
      snprintf(text, sizeof(text), measuredFormat, static_cast<unsigned>(measured));
      renderer.drawText(SMALL_FONT_ID, SIDE_MARGIN, y, text);
    }
    y += renderer.getLineHeight(SMALL_FONT_ID) + 28;
  };

  drawBlock(tr(STR_BATTERY_ASLEEP), summary.asleepSeconds >= MIN_ASLEEP_SECONDS, tr(STR_BATTERY_PER_DAY_FORMAT),
            rateTenths(summary.asleepDrop, summary.asleepSeconds, 24u * 60u * 60u),
            tr(STR_BATTERY_MEASURED_HOURS_FORMAT), summary.asleepSeconds / 3600u);
  drawBlock(tr(STR_BATTERY_AWAKE), summary.awakeSeconds >= MIN_AWAKE_SECONDS, tr(STR_BATTERY_PER_HOUR_FORMAT),
            rateTenths(summary.awakeDrop, summary.awakeSeconds, 60u * 60u), tr(STR_BATTERY_MEASURED_HOURS_FORMAT),
            summary.awakeSeconds / 3600u);
  drawBlock(tr(STR_BATTERY_SLEEP_SYNC), summary.syncCount > 0, tr(STR_BATTERY_PER_SYNC_FORMAT),
            rateTenths(summary.syncDrop, summary.syncCount, 1u), tr(STR_BATTERY_MEASURED_SYNCS_FORMAT),
            summary.syncCount);

  for (const auto& line : renderer.wrappedText(SMALL_FONT_ID, tr(STR_BATTERY_USE_NOTE), width, 3)) {
    renderer.drawText(SMALL_FONT_ID, SIDE_MARGIN, y, line.c_str());
    y += renderer.getLineHeight(SMALL_FONT_ID);
  }

  const auto labels = mappedInput.mapLabels(mappedInput.withBackArrow(tr(STR_BACK)), "", "", "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  renderer.displayBuffer();
}
