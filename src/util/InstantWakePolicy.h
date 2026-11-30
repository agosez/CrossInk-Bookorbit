#pragma once

#include <cstdint>

// Instant Wake (Settings > System > Device > Instant Wake, SETTINGS.instantWakeMinutes).
//
// A sleep starts as usual (place saved, sleep screen drawn, Wi-Fi off) but the chip then
// waits in light sleep, RAM and PSRAM kept, for the chosen minutes. A Power press in that
// window wakes the running device in about a second. When the window runs out the chip
// wakes itself, the screen untouched, and finishes the sleep the ordinary way: the sleep
// sync when it is on, then deep sleep. See runInstantWakeSleep() in main.cpp.
namespace InstantWakePolicy {

constexpr uint8_t STEP_MINUTES = 15;
constexpr uint8_t MAX_MINUTES = 180;
constexpr uint8_t DEFAULT_MINUTES = 60;
// Presses that wake the chip but do not qualify as a wake (too short when only a long
// press wakes, or noise on the line). Past this many the window ends early, so a stuck
// or bouncing button cannot keep the chip out of deep sleep.
constexpr uint8_t MAX_FALSE_WAKES = 50;

// Off, or whole steps up to the maximum: a hand-edited settings file rounds up to a step.
constexpr uint8_t sanitizeMinutes(const uint8_t minutes) {
  if (minutes == 0) return 0;
  if (minutes >= MAX_MINUTES) return MAX_MINUTES;
  return static_cast<uint8_t>((minutes + STEP_MINUTES - 1) / STEP_MINUTES * STEP_MINUTES);
}

constexpr uint32_t windowMs(const uint8_t minutes) { return static_cast<uint32_t>(sanitizeMinutes(minutes)) * 60000UL; }

// Why light sleep returned.
enum class Wake : uint8_t { Timer, PowerButton, Other };

// What follows that wake.
enum class Next : uint8_t {
  WakeUp,       // a qualifying Power press: the device comes back in place
  SleepAgain,   // a false wake with time left: light sleep for the rest of the window
  FinishSleep,  // the window is over (or too many false wakes): sync, then deep sleep
};

// falseWakes counts this wake too when it is a false one.
constexpr Next afterWake(const Wake wake, const bool pressQualified, const uint32_t remainingMs,
                         const uint8_t falseWakes) {
  if (wake == Wake::PowerButton && pressQualified) return Next::WakeUp;
  if (wake == Wake::Timer || remainingMs == 0) return Next::FinishSleep;
  return falseWakes >= MAX_FALSE_WAKES ? Next::FinishSleep : Next::SleepAgain;
}

}  // namespace InstantWakePolicy
