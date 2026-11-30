#include "DevicePinActivity.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>

#include <cstdio>
#include <cstring>
#include <utility>

#include "BootRoute.h"
#include "MappedInputManager.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace {
constexpr uint8_t MAX_TRIES = 5;
constexpr unsigned long WAIT_MS = 30UL * 1000UL;
constexpr int BOX_SIZE = 72;
constexpr int BOX_GAP = 18;

// Kept across the screen's instances for this boot, so leaving and reopening the prompt
// (Settings) or sleeping at it does not reset the count. A restart does: the PIN guards
// the screens, not the card.
uint8_t failedTries = 0;
unsigned long waitUntilMs = 0;
bool waitActive = false;
}  // namespace

bool DevicePinActivity::waiting() const { return waitActive && static_cast<long>(waitUntilMs - millis()) > 0; }

void DevicePinActivity::onEnter() {
  Activity::onEnter();
  renderer.setOrientation(GfxRenderer::Orientation::Portrait);
  resetEntry();
  confirming = false;
  message = Message::None;
  showingWait = waiting();
  firstPaint = true;
  if (mode == Mode::Unlock) LOG_INF("PIN", "Device PIN: locked");
  requestUpdate();
}

void DevicePinActivity::resetEntry() {
  memset(digits, 0, sizeof(digits));
  box = 0;
}

void DevicePinActivity::adjustDigit(const int delta) {
  digits[box] = static_cast<uint8_t>((digits[box] + 10 + delta) % 10);
  requestUpdate();
}

void DevicePinActivity::submit() {
  if (mode == Mode::SetNew) {
    if (!confirming) {
      memcpy(firstEntry, digits, sizeof(digits));
      confirming = true;
      message = Message::None;
      resetEntry();
      requestUpdate();
      return;
    }
    if (memcmp(firstEntry, digits, sizeof(digits)) != 0) {
      LOG_INF("PIN", "Device PIN: entries did not match");
      confirming = false;
      message = Message::Mismatch;
      resetEntry();
      requestUpdate();
      return;
    }
    ActivityResult result;
    result.isCancelled = !DevicePinStore::save(digits);
    setResult(std::move(result));
    finish();
    return;
  }

  if (!DevicePinStore::matches(digits)) {
    failedTries++;
    LOG_INF("PIN", "Device PIN: wrong (%u of %u)", static_cast<unsigned>(failedTries),
            static_cast<unsigned>(MAX_TRIES));
    message = Message::Wrong;
    resetEntry();
    if (failedTries >= MAX_TRIES) {
      failedTries = 0;
      waitActive = true;
      waitUntilMs = millis() + WAIT_MS;
      showingWait = true;
      LOG_INF("PIN", "Device PIN: too many tries, waiting %lu s", WAIT_MS / 1000UL);
    }
    requestUpdate();
    return;
  }

  failedTries = 0;
  if (mode == Mode::Unlock) {
    LOG_INF("PIN", "Device PIN: unlocked");
    finishBootRoute();
    return;
  }
  setResult(ActivityResult{});
  finish();
}

void DevicePinActivity::loop() {
  using Button = MappedInputManager::Button;
  if (showingWait) {
    if (waiting()) return;  // Every button waits too, Back included.
    waitActive = false;
    showingWait = false;
    message = Message::None;
    requestUpdate();
    return;
  }

  if (mappedInput.wasPressed(Button::Up) || mappedInput.wasPressed(Button::Right)) {
    adjustDigit(1);
    return;
  }
  if (mappedInput.wasPressed(Button::Down) || mappedInput.wasPressed(Button::Left)) {
    adjustDigit(-1);
    return;
  }
  // Releases, so the press that unlocks cannot reach the screen that opens next.
  if (mappedInput.wasReleased(Button::Confirm)) {
    if (box + 1 < DevicePinStore::PIN_LENGTH) {
      box++;
      requestUpdate();
    } else {
      submit();
    }
    return;
  }
  if (mappedInput.wasReleased(Button::Back)) {
    if (box > 0) {
      box--;
      requestUpdate();
    } else if (mode == Mode::SetNew && confirming) {
      confirming = false;
      resetEntry();
      requestUpdate();
    } else if (mode != Mode::Unlock) {
      ActivityResult result;
      result.isCancelled = true;
      setResult(std::move(result));
      finish();
    }
  }
}

void DevicePinActivity::render(RenderLock&&) {
  renderer.clearScreen();
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int width = renderer.getScreenWidth();
  const int height = renderer.getScreenHeight();
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, width, metrics.headerHeight}, tr(STR_DEVICE_PIN));

  const char* prompt = mode == Mode::Verify   ? tr(STR_DEVICE_PIN_CURRENT)
                       : mode == Mode::SetNew ? (confirming ? tr(STR_DEVICE_PIN_AGAIN) : tr(STR_DEVICE_PIN_CHOOSE))
                                              : tr(STR_DEVICE_PIN_ENTER);
  const int boxesWidth = static_cast<int>(DevicePinStore::PIN_LENGTH) * BOX_SIZE +
                         (static_cast<int>(DevicePinStore::PIN_LENGTH) - 1) * BOX_GAP;
  const int boxY = height / 2 - BOX_SIZE;
  renderer.drawCenteredText(UI_12_FONT_ID, boxY - 60, prompt, true, EpdFontFamily::BOLD);

  const int digitY = boxY + (BOX_SIZE - renderer.getLineHeight(UI_12_FONT_ID)) / 2;
  for (size_t i = 0; i < DevicePinStore::PIN_LENGTH; i++) {
    const int x = (width - boxesWidth) / 2 + static_cast<int>(i) * (BOX_SIZE + BOX_GAP);
    const bool current = !showingWait && i == box;
    renderer.drawRoundedRect(x, boxY, BOX_SIZE, BOX_SIZE, current ? 4 : 1, 10, true);
    // The current digit shows; the ones already entered stay hidden behind a dot.
    char text[4] = {};
    if (current) {
      text[0] = static_cast<char>('0' + digits[i]);
    } else if (!showingWait && i < box) {
      snprintf(text, sizeof(text), "%s", "\xE2\x80\xA2");  // •
    }
    if (text[0] != '\0') {
      const int textWidth = renderer.getTextWidth(UI_12_FONT_ID, text, EpdFontFamily::BOLD);
      renderer.drawText(UI_12_FONT_ID, x + (BOX_SIZE - textWidth) / 2, digitY, text, true, EpdFontFamily::BOLD);
    }
  }

  int messageY = boxY + BOX_SIZE + 40;
  const int textWidth = width - 2 * 30;
  if (showingWait) {
    char wait[96];
    snprintf(wait, sizeof(wait), tr(STR_DEVICE_PIN_WAIT_FORMAT), static_cast<unsigned>(WAIT_MS / 1000UL));
    renderer.drawCenteredText(UI_10_FONT_ID, messageY, wait, true, EpdFontFamily::BOLD);
    messageY += renderer.getLineHeight(UI_10_FONT_ID) + 16;
    for (const auto& line : renderer.wrappedText(UI_10_FONT_ID, tr(STR_DEVICE_PIN_FORGOT_HINT), textWidth, 4)) {
      renderer.drawCenteredText(UI_10_FONT_ID, messageY, line.c_str());
      messageY += renderer.getLineHeight(UI_10_FONT_ID);
    }
  } else if (message == Message::Wrong) {
    renderer.drawCenteredText(UI_10_FONT_ID, messageY, tr(STR_DEVICE_PIN_WRONG), true, EpdFontFamily::BOLD);
  } else if (message == Message::Mismatch) {
    renderer.drawCenteredText(UI_10_FONT_ID, messageY, tr(STR_DEVICE_PIN_MISMATCH), true, EpdFontFamily::BOLD);
  }

  if (!showingWait) {
    const bool lastBox = box + 1 >= DevicePinStore::PIN_LENGTH;
    const bool backLeaves = box == 0 && !(mode == Mode::SetNew && confirming);
    const char* back = backLeaves ? (mode == Mode::Unlock ? "" : tr(STR_CANCEL)) : tr(STR_BACK);
    const auto labels = mappedInput.mapLabels(back, lastBox ? tr(STR_OK) : tr(STR_NEXT_FIELD), "-", "+");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  }

  // The first paint clears the sleep screen it replaces on a wake.
  renderer.displayBuffer(firstPaint ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH);
  firstPaint = false;
}
