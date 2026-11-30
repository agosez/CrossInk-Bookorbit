#pragma once

#include <cstdint>

// Battery Use (Settings > System > Device > Battery Use): how fast the battery drains
// asleep, awake and in each sleep sync.
//
// The device records an event at each change of state, with the time and the battery
// percentage. The time between two events is one interval, classed by the pair:
//
//   Wake -> Sleep                                   awake
//   Sleep or SyncEnd -> Wake or SyncStart           asleep
//   SyncStart -> SyncEnd                            one sleep sync
//
// Any other pair (a reset with no sleep recorded, say) is not counted, and neither is an
// interval that saw the charger or a rising percentage, or whose clock was not plausible.
// Only the last event and a ring of the last counted intervals are kept, in
// /.crosspoint/battery_usage.bin (docs/file-formats.md), so the figures follow recent use.
namespace BatteryUsage {

constexpr char FILE_PATH[] = "/.crosspoint/battery_usage.bin";

enum class Event : uint8_t {
  None = 0,
  Wake = 1,       // a boot or wake the reader sees (Instant Wake's light-sleep wake too)
  Sleep = 2,      // the device goes to sleep
  SyncStart = 3,  // the sleep sync starts behind the sleep screen
  SyncEnd = 4,    // the sleep sync is done and the device goes back to sleep
};

enum class Kind : uint8_t { None = 0, Asleep = 1, Awake = 2, Sync = 3 };

// The interval between two events, before the charger and clock checks.
Kind classify(Event from, Event to);

// Samples the battery and the clock and records the event. Never fatal.
void record(Event event);

struct Summary {
  uint32_t asleepSeconds = 0;
  uint32_t asleepDrop = 0;  // percentage points
  uint32_t awakeSeconds = 0;
  uint32_t awakeDrop = 0;
  uint32_t syncCount = 0;
  uint32_t syncDrop = 0;
};

// Sums the kept intervals. False when the file is missing or unreadable.
bool summarize(Summary& out);

}  // namespace BatteryUsage
