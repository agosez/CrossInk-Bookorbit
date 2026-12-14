#pragma once

#include <cstdint>

/**
 * The integration harness's hooks into the BookOrbit syncs (test/integration/), read from the
 * environment. Synthetic input cannot be scheduled across the silent network reboot (the
 * simulator only promotes after-wake input scripts on deep-sleep wakes), so the harness
 * answers the sync's screens and ends the run through these instead. Outside the simulator
 * they answer nothing, and the branches they guard compile away.
 */
namespace BookOrbitSyncSimHooks {

// CROSSINK_SIM_BOOKORBIT_CHOICE: "upload" uploads this device's position, any other value
// applies the server's. The "no progress on the server yet" prompt uploads for any value.
enum class Choice : uint8_t { None, Apply, Upload };

#ifdef SIMULATOR
Choice scriptedChoice();
// CROSSINK_SIM_BOOKORBIT_UPDATE: take the book update the sync offers.
bool updateScripted();
// CROSSINK_SIM_BOOKORBIT_QUIT_AFTER_SYNC: a scripted run, which declines the update offer.
bool runScripted();
// CROSSINK_SIM_BOOKORBIT_DOWNLOAD: a scripted run downloads the books read elsewhere that a
// sync of all books offers, instead of skipping them.
bool downloadScripted();
// Ends a scripted run where a sync settles, once its files and uploads are written: logs
// "Simulator sync scenario finished (what=value)", or "(what)" for a negative value.
void endRunIfScripted(const char* what, int value = -1);
#else
constexpr Choice scriptedChoice() { return Choice::None; }
constexpr bool updateScripted() { return false; }
constexpr bool runScripted() { return false; }
constexpr bool downloadScripted() { return false; }
inline void endRunIfScripted(const char*, int = -1) {}
#endif

}  // namespace BookOrbitSyncSimHooks
