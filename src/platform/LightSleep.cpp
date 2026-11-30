#include "LightSleep.h"

#include <Arduino.h>
#include <HalDisplay.h>
#include <HalGPIO.h>
#include <Logging.h>

#include "AppCapabilities.h"

#if CROSSINK_APP_INSTANT_WAKE

#ifndef SIMULATOR
#include <BoardConfig.h>
#include <WiFi.h>
#include <driver/gpio.h>
#include <esp_sleep.h>
#endif

namespace {
// A press has to stay down this long to count as one, as for a deep-sleep wake.
constexpr unsigned long PRESS_STABLE_MS = 10;
// How often the simulator looks at the button while it stands in for light sleep.
constexpr unsigned long SIM_POLL_MS = 10;

#ifndef SIMULATOR
// Wi-Fi at Home is off by now, but a screen that ran its own network may have left the
// radio up: it would keep drawing power and drop the connection anyway.
void radioOff() {
  const wifi_mode_t mode = WiFi.getMode();
  if (mode == WIFI_MODE_NULL) return;
  LOG_INF("SLP", "Wi-Fi off before light sleep (mode=%d)", static_cast<int>(mode));
  if (mode & WIFI_MODE_AP) WiFi.softAPdisconnect(true);
  if (mode & WIFI_MODE_STA) WiFi.disconnect(true);
  delay(30);
  WiFi.mode(WIFI_OFF);
}

// The battery latch keeps the board powered. It is driven high while awake; hold that
// level through light sleep so nothing can let it drop.
void holdLatches(const bool hold) {
  for (const int8_t pin : {BoardConfig::ACTIVE.power.latch0, BoardConfig::ACTIVE.power.latch1}) {
    if (pin < 0 || BoardConfig::latchConflictsWithBus(pin)) continue;
    const auto latch = static_cast<gpio_num_t>(pin);
    if (hold) {
      gpio_hold_en(latch);
    } else {
      gpio_hold_dis(latch);
    }
  }
}
#endif
}  // namespace

bool LightSleep::available() {
#ifdef SIMULATOR
  return true;
#else
  return BoardConfig::ACTIVE.input.power >= 0;
#endif
}

bool LightSleep::powerHeld() {
#ifdef SIMULATOR
  gpio.update();
  return gpio.isPressed(HalGPIO::BTN_POWER);
#else
  return gpio.isPowerButtonPhysicallyPressed();
#endif
}

void LightSleep::waitForPowerRelease(const uint32_t timeoutMs) {
  const unsigned long start = millis();
  while (powerHeld() && millis() - start < timeoutMs) delay(SIM_POLL_MS);
}

InstantWakePolicy::Wake LightSleep::sleepFor(const uint32_t timeoutMs) {
  using InstantWakePolicy::Wake;
#ifdef SIMULATOR
  const unsigned long start = millis();
  while (millis() - start < timeoutMs) {
    if (powerHeld()) return Wake::PowerButton;
    if (display.shouldQuit()) return Wake::Timer;
    delay(SIM_POLL_MS);
  }
  return Wake::Timer;
#else
  radioOff();
  const auto powerPin = static_cast<gpio_num_t>(BoardConfig::ACTIVE.input.power);
  const bool activeHigh = BoardConfig::ACTIVE.input.powerActiveHigh;
  // Input capture's edge handler stays installed on this pin. The wake turns it level
  // triggered, so mask it first: a held press must not storm the CPU with interrupts.
  // The wake itself does not depend on this mask.
  gpio_intr_disable(powerPin);
  holdLatches(true);
  esp_sleep_enable_timer_wakeup(static_cast<uint64_t>(timeoutMs) * 1000ULL);
  gpio_wakeup_enable(powerPin, activeHigh ? GPIO_INTR_HIGH_LEVEL : GPIO_INTR_LOW_LEVEL);
  esp_sleep_enable_gpio_wakeup();
#ifdef ENABLE_SERIAL_LOG
  logSerial.flush();
#endif
  const esp_err_t result = esp_light_sleep_start();
  const auto cause = esp_sleep_get_wakeup_cause();
  gpio_wakeup_disable(powerPin);
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
  // Back to the edge interrupt input capture listens to.
  gpio_set_intr_type(powerPin, GPIO_INTR_ANYEDGE);
  gpio_intr_enable(powerPin);
  holdLatches(false);
  if (result != ESP_OK) {
    LOG_ERR("SLP", "Light sleep refused (%d)", static_cast<int>(result));
    return Wake::Other;
  }
  if (cause == ESP_SLEEP_WAKEUP_TIMER) return Wake::Timer;
  if (cause == ESP_SLEEP_WAKEUP_GPIO) return Wake::PowerButton;
  return Wake::Other;
#endif
}

bool LightSleep::pressQualifies(const bool shortPressWakes, const uint16_t longHoldMs) {
  const unsigned long start = millis();
  const unsigned long holdMs = shortPressWakes ? PRESS_STABLE_MS : longHoldMs;
  if (!powerHeld()) return false;
  while (millis() - start < holdMs) {
    delay(1);
    if (!powerHeld()) return false;
  }
  return true;
}

#endif
