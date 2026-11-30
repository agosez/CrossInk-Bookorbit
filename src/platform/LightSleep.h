#pragma once

#include <cstdint>

#include "util/InstantWakePolicy.h"

// The light sleep under Instant Wake (see InstantWakePolicy.h). The chip pauses with RAM,
// PSRAM, the open files and the panel's image kept, and resumes in place. The simulator
// has no light sleep: it polls the Power button for the same time instead.
namespace LightSleep {

// Whether this board has a Power button that can wake it from light sleep.
bool available();

// True while the Power button is held down.
bool powerHeld();

// Waits, up to timeoutMs, for the Power button to come up: a level wake would fire at
// once on a press that is still down.
void waitForPowerRelease(uint32_t timeoutMs);

// Light sleep until timeoutMs passes or the Power button goes down.
InstantWakePolicy::Wake sleepFor(uint32_t timeoutMs);

// After a Power wake: whether the press is a wake. When a short press wakes the device it
// only has to be steady past debounce; otherwise it has to be held for longHoldMs, timed
// from the wake, as a deep-sleep wake is (HalGPIO::verifyPowerButtonWakeup).
bool pressQualifies(bool shortPressWakes, uint16_t longHoldMs);

}  // namespace LightSleep
