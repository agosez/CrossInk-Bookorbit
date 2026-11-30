#include "BatteryUsage.h"

#include <HalGPIO.h>
#include <HalPowerManager.h>
#include <HalStorage.h>
#include <Logging.h>

#include <cstring>
#include <ctime>

namespace BatteryUsage {
namespace {

// Layout, little-endian. A 16-byte header:
//   u32 magic "BUSE", u8 version, u8 last event, u8 last percent, u8 last charging,
//   u32 last event's UTC epoch, u16 next ring slot, u16 intervals kept
// then CAPACITY intervals of 8 bytes: u32 seconds, u8 kind, u8 percentage points, u16 0.
constexpr uint32_t MAGIC = 0x45535542;  // "BUSE"
constexpr uint8_t VERSION = 1;
constexpr uint16_t CAPACITY = 128;
constexpr size_t HEADER_SIZE = 16;
constexpr size_t INTERVAL_SIZE = 8;
// 2020-01-01, as WallClock::MIN_PLAUSIBLE_EPOCH: before it the clock was not set.
constexpr uint32_t MIN_PLAUSIBLE_EPOCH = 1577836800u;
// A longer interval means the clock jumped, or the battery ran flat and was recharged.
constexpr uint32_t MAX_INTERVAL_SECONDS = 30u * 24u * 60u * 60u;

struct Header {
  Event lastEvent = Event::None;
  uint8_t lastPercent = 0;
  bool lastCharging = false;
  uint32_t lastEpoch = 0;
  uint16_t head = 0;
  uint16_t count = 0;
};

void encodeHeader(const Header& header, uint8_t* raw) {
  memset(raw, 0, HEADER_SIZE);
  memcpy(raw, &MAGIC, sizeof(MAGIC));
  raw[4] = VERSION;
  raw[5] = static_cast<uint8_t>(header.lastEvent);
  raw[6] = header.lastPercent;
  raw[7] = header.lastCharging ? 1 : 0;
  memcpy(raw + 8, &header.lastEpoch, sizeof(header.lastEpoch));
  memcpy(raw + 12, &header.head, sizeof(header.head));
  memcpy(raw + 14, &header.count, sizeof(header.count));
}

bool decodeHeader(const uint8_t* raw, Header& header) {
  uint32_t magic = 0;
  memcpy(&magic, raw, sizeof(magic));
  if (magic != MAGIC || raw[4] != VERSION || raw[5] > static_cast<uint8_t>(Event::SyncEnd)) return false;
  header.lastEvent = static_cast<Event>(raw[5]);
  header.lastPercent = raw[6];
  header.lastCharging = raw[7] != 0;
  memcpy(&header.lastEpoch, raw + 8, sizeof(header.lastEpoch));
  memcpy(&header.head, raw + 12, sizeof(header.head));
  memcpy(&header.count, raw + 14, sizeof(header.count));
  return header.head < CAPACITY && header.count <= CAPACITY;
}

const char* eventName(const Event event) {
  switch (event) {
    case Event::Wake:
      return "wake";
    case Event::Sleep:
      return "sleep";
    case Event::SyncStart:
      return "sync-start";
    case Event::SyncEnd:
      return "sync-end";
    case Event::None:
      break;
  }
  return "none";
}

}  // namespace

Kind classify(const Event from, const Event to) {
  switch (from) {
    case Event::Wake:
      return to == Event::Sleep ? Kind::Awake : Kind::None;
    case Event::Sleep:
    case Event::SyncEnd:
      return to == Event::Wake || to == Event::SyncStart ? Kind::Asleep : Kind::None;
    case Event::SyncStart:
      return to == Event::SyncEnd ? Kind::Sync : Kind::None;
    case Event::None:
      break;
  }
  return Kind::None;
}

void record(const Event event) {
  if (!Storage.ready()) return;
  const time_t rawNow = time(nullptr);
  const uint32_t now = rawNow > 0 ? static_cast<uint32_t>(rawNow) : 0;
  const uint16_t rawPercent = powerManager.getBatteryPercentage();
  const uint8_t percent = static_cast<uint8_t>(rawPercent > 100 ? 100 : rawPercent);
  const bool charging = gpio.isUsbConnected();

  Storage.mkdir("/.crosspoint");
  HalFile file = Storage.open(FILE_PATH, O_RDWR | O_CREAT);
  if (!file) {
    LOG_ERR("BATUSE", "Could not open %s", FILE_PATH);
    return;
  }
  uint8_t raw[HEADER_SIZE] = {};
  Header header;
  const bool known = file.read(raw, sizeof(raw)) == static_cast<int>(sizeof(raw)) && decodeHeader(raw, header);
  if (!known) header = Header{};

  const Kind kind = classify(header.lastEvent, event);
  const uint32_t seconds = now >= header.lastEpoch ? now - header.lastEpoch : 0;
  const bool counted = kind != Kind::None && !header.lastCharging && !charging &&
                       header.lastEpoch >= MIN_PLAUSIBLE_EPOCH && now >= header.lastEpoch &&
                       seconds <= MAX_INTERVAL_SECONDS && percent <= header.lastPercent;
  bool ok = true;
  if (counted) {
    uint8_t interval[INTERVAL_SIZE] = {};
    memcpy(interval, &seconds, sizeof(seconds));
    interval[4] = static_cast<uint8_t>(kind);
    interval[5] = static_cast<uint8_t>(header.lastPercent - percent);
    ok = file.seekSet(HEADER_SIZE + static_cast<size_t>(header.head) * INTERVAL_SIZE) &&
         file.write(interval, sizeof(interval)) == sizeof(interval);
    header.head = static_cast<uint16_t>((header.head + 1) % CAPACITY);
    if (header.count < CAPACITY) header.count++;
  }
  header.lastEvent = event;
  header.lastPercent = percent;
  header.lastCharging = charging;
  header.lastEpoch = now;
  encodeHeader(header, raw);
  ok = ok && file.seekSet(0) && file.write(raw, sizeof(raw)) == sizeof(raw);
  file.flush();
  file.close();
  if (!ok) {
    LOG_ERR("BATUSE", "Could not write %s", FILE_PATH);
    return;
  }
  LOG_INF("BATUSE", "Battery use: %s at %u%%%s, counted=%d", eventName(event), static_cast<unsigned>(percent),
          charging ? " (charging)" : "", counted ? 1 : 0);
}

bool summarize(Summary& out) {
  out = Summary{};
  if (!Storage.exists(FILE_PATH)) return false;
  HalFile file;
  if (!Storage.openFileForRead("BATUSE", FILE_PATH, file)) return false;
  uint8_t raw[HEADER_SIZE] = {};
  Header header;
  if (file.read(raw, sizeof(raw)) != static_cast<int>(sizeof(raw)) || !decodeHeader(raw, header)) {
    file.close();
    LOG_ERR("BATUSE", "Ignoring an unreadable %s", FILE_PATH);
    return false;
  }
  bool ok = true;
  for (uint16_t i = 0; i < header.count; i++) {
    uint8_t interval[INTERVAL_SIZE];
    if (file.read(interval, sizeof(interval)) != static_cast<int>(sizeof(interval))) {
      ok = false;
      break;
    }
    uint32_t seconds = 0;
    memcpy(&seconds, interval, sizeof(seconds));
    const uint8_t drop = interval[5];
    switch (static_cast<Kind>(interval[4])) {
      case Kind::Asleep:
        out.asleepSeconds += seconds;
        out.asleepDrop += drop;
        break;
      case Kind::Awake:
        out.awakeSeconds += seconds;
        out.awakeDrop += drop;
        break;
      case Kind::Sync:
        out.syncCount++;
        out.syncDrop += drop;
        break;
      case Kind::None:
        break;
    }
  }
  file.close();
  if (!ok) LOG_ERR("BATUSE", "Short read of %s", FILE_PATH);
  return ok;
}

}  // namespace BatteryUsage
