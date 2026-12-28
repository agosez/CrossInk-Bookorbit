"""Compile TrustedTime against host stubs and check its timezone contract."""

from pathlib import Path
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]

STUBS = {
    "Arduino.h": r'''
#pragma once
#include <cstdlib>
#include <ctime>
#include <cassert>
#include <sys/time.h>
inline int simulatedSetTime(const timeval*, const void*) { return 0; }
#define settimeofday simulatedSetTime
using portMUX_TYPE = int;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(lock) ((void)(lock))
#define portEXIT_CRITICAL(lock) ((void)(lock))
inline bool enabled = false;
inline bool completed = true;
inline int configurations = 0;
inline unsigned long ticks = 0;
inline bool coreLocked = false;
inline int dnsClears = 0;
#define pdMS_TO_TICKS(ms) (ms)
inline unsigned long millis() { return ticks; }
inline void delay(unsigned long ms) { ticks += ms; }
inline void configTzTime(const char* tz, const char*) {
  enabled = true;
  ++configurations;
  setenv("TZ", tz, 1);
  tzset();
}
''',
    "Preferences.h": r'''
#pragma once
#include <cstdint>
// Stands in for the NVS floor: keeps the last written value for the process so
// init()'s restore and adopt()'s wear guard are observable.
#include <cstring>
inline int64_t storedFloor = 0;
inline int64_t storedClock = 0;
struct Preferences {
  bool begin(const char*, bool) { return true; }
  static int64_t& slot(const char* key) { return strcmp(key, "clock") == 0 ? storedClock : storedFloor; }
  int64_t getLong64(const char* key, int64_t value) { return value ? value : slot(key); }
  void putLong64(const char* key, int64_t v) { slot(key) = v; }
  void end() {}
};
''',
    "Logging.h": '#pragma once\n#define LOG_DBG(...) ((void)0)\n#define LOG_ERR(...) ((void)0)\n',
    "esp_attr.h": '#pragma once\n#define RTC_NOINIT_ATTR\n',
    "esp_system.h": r'''
#pragma once
enum esp_reset_reason_t { ESP_RST_POWERON = 1, ESP_RST_SW = 3, ESP_RST_DEEPSLEEP = 8 };
inline esp_reset_reason_t resetReason = ESP_RST_POWERON;
inline esp_reset_reason_t esp_reset_reason() { return resetReason; }
''',
    "esp_netif.h": r'''
#pragma once
#include <Arduino.h>
using esp_err_t = int;
constexpr esp_err_t ESP_OK = 0;
inline const char* esp_err_to_name(esp_err_t) { return "test"; }
inline esp_err_t esp_netif_tcpip_exec(esp_err_t (*fn)(void*), void* arg) {
  coreLocked = true;
  auto result = fn(arg);
  coreLocked = false;
  return result;
}
''',
    "esp_netif_sntp.h": r'''
#pragma once
#include <esp_netif.h>
#include <esp_sntp.h>
struct esp_sntp_config_t { void (*sync_cb)(timeval*); };
#define ESP_NETIF_SNTP_DEFAULT_CONFIG(server) esp_sntp_config_t{nullptr}
inline bool managed = false;
inline esp_err_t esp_netif_sntp_init(const esp_sntp_config_t* config) {
  // Regression: deinit alone does not stop a raw Arduino SNTP client.
  assert(!enabled);
  managed = enabled = true;
  ++configurations;
  syncCallback = config->sync_cb;
  return ESP_OK;
}
inline esp_err_t esp_netif_sntp_sync_wait(unsigned long ms) {
  ticks += ms;
  if (completed) { assert(syncCallback); syncCallback(nullptr); }
  return completed ? ESP_OK : -1;
}
inline void esp_netif_sntp_deinit() {
  if (managed) { managed = enabled = false; syncCallback = nullptr; }
}
''',
    "lwip/apps/sntp.h": r'''
#pragma once
#include <Arduino.h>
inline void sntp_stop() { assert(coreLocked); enabled = false; }
''',
    "lwip/dns.h": r'''
#pragma once
#include <Arduino.h>
inline void dns_clear_cache() { assert(coreLocked); ++dnsClears; }
''',
    "esp_sntp.h": r'''
#pragma once
#include <Arduino.h>
constexpr int SNTP_SYNC_STATUS_COMPLETED = 1;
inline bool esp_sntp_enabled() { return enabled; }
inline int sntp_get_sync_status() { return completed ? SNTP_SYNC_STATUS_COMPLETED : 0; }
inline void (*syncCallback)(timeval*) = nullptr;
inline void sntp_set_time_sync_notification_cb(void (*cb)(timeval*)) { syncCallback = cb; }
''',
}

CHECK = r'''
#include <TrustedTime.h>
#include <esp_sntp.h>
#include <Arduino.h>
#include <Preferences.h>
#include <cassert>
#include <cstring>
int main() {
  // adopt(): the RTC baseline. Runs before the SNTP checks so the in-RAM floor
  // still starts at 0. Asserted on the floor, not on time(): settimeofday()
  // cannot move the clock of whatever host runs this check. Baselines come from
  // the host clock rather than fixed dates so the checks stay valid on any date,
  // and trustedNow() stays out of the sequence because it raises the floor to
  // the host clock, which would decide these adopts instead of the epoch under
  // test.
  storedFloor = 0;
  // A device with no RTC contributes no epoch, and an unset chip answers
  // 2000-01-01; neither may install a clock.
  trustedtime::adopt(0);
  trustedtime::adopt(946684800);
  assert(storedFloor == 0);

  // Deep-sleep wake: the system clock is live while the floor is still empty,
  // so a stale RTC must not rewind it. The host clock stands in for the one
  // deep sleep preserves, so it must be a plausible date with a day's room on
  // each side for the stale epoch and for the clock ticking under the read.
  const int64_t live = static_cast<int64_t>(time(nullptr));
  if (live >= 1735689600LL + 86400 && live <= 4102444800LL - 86400) {
    trustedtime::adopt(live - 86400);
    const int64_t after = static_cast<int64_t>(time(nullptr));
    // The clock adopt() actually read is somewhere in that window, so the floor
    // it wrote has to land in it too. A stale RTC would write live - 86400.
    if (after >= 1735689600LL && after <= 4102444800LL) {
      assert(storedFloor >= live && storedFloor <= after);
    }
  }

  // Ahead of any clock the host has, so the adopts below are decided by the
  // epoch under test; floored so they still mean something on a host whose own
  // clock is not a plausible date.
  const int64_t base = live > 1735689600LL ? live : 1735689600LL;
  const int64_t rtcNow = base + 3600;
  trustedtime::adopt(rtcNow);
  assert(storedFloor == rtcNow);

  // A lagging RTC must not move the floor: adopt() writes it only when the
  // epoch moves forward.
  trustedtime::adopt(rtcNow - 86400);
  assert(storedFloor == rtcNow);

  // A chip whose calendar runs a year past the floor we already trust is
  // faulty, not right. Still inside the 2100 window, so this is the lead check
  // and not the range check.
  trustedtime::adopt(rtcNow + 400 * 86400);
  assert(storedFloor == rtcNow);

  // Past the supported window (2100) a value is a fault, not a date, and the
  // floor never lowers again -- adopting it would lock out every real clock.
  trustedtime::adopt(4102444801);
  assert(storedFloor == rtcNow);

  trustedtime::adopt(rtcNow + 3600);
  assert(storedFloor == rtcNow + 3600);

  // init()'s floor restore must leave an adopted floor alone, and a clock the
  // floor already trusts is reported rather than pulled back to the host date.
  trustedtime::init();
  assert(trustedtime::trustedNow() >= rtcNow + 3600);
  assert(storedFloor == rtcNow + 3600);

  const char* zone = "EST5EDT,M3.2.0,M11.1.0";
  setenv("TZ", zone, 1);
  tzset();
  trustedtime::startSync();
  assert(configurations == 1 && strcmp(getenv("TZ"), zone) == 0);
  trustedtime::startSync();
  assert(configurations == 1);
  syncCallback = nullptr; // Existing HAL synchronization releases its SNTP service.
  trustedtime::startSync();
  assert(syncCallback != nullptr);
  syncCallback(nullptr);
  assert(trustedtime::syncNow(200));
  assert(configurations == 2 && strcmp(getenv("TZ"), zone) == 0);
  assert(!enabled && dnsClears == 2);
  completed = false;
  assert(!trustedtime::syncNow(200));
  assert(!enabled && dnsClears == 4);
  assert(strcmp(getenv("TZ"), zone) == 0);
  unsetenv("TZ");
  enabled = false;
  trustedtime::startSync();
  assert(strcmp(getenv("TZ"), "UTC0") == 0);
}
'''

# A clock chip that ran fast, then a sync that corrects it. Includes TrustedTime.cpp so the
# clock can be simulated and each boot can start with an empty in-RAM floor.
FAST_RTC_CHECK = r'''
#include <cassert>
#include <cstdint>
#include <ctime>
#include <sys/time.h>
inline time_t clockNow = 0;
inline time_t simTime(time_t* out) {
  if (out) *out = clockNow;
  return clockNow;
}
#include <Arduino.h>
#undef settimeofday
inline int simSetTime(const timeval* tv, const void*) {
  clockNow = tv->tv_sec;
  return 0;
}
#define time(arg) simTime(arg)
#define settimeofday simSetTime
#include "TrustedTime.cpp"

constexpr int64_t UTC = 1798243200;  // 2026-12-26 00:00:00 UTC
constexpr int64_t FAST = UTC + 3 * 3600;

void boot(const esp_reset_reason_t reason, const int64_t rtc) {
  resetReason = reason;
  if (reason == ESP_RST_POWERON) clockNow = 0;
  trustedtime::ramFloor = 0;
  trustedtime::initWallClock();
  trustedtime::adopt(rtc);
  trustedtime::init();
}

// What SNTP does on an answer: set the clock, then call back.
void sntpAnswers(const int64_t epoch) {
  clockNow = epoch;
  timeval tv = {static_cast<time_t>(epoch), 0};
  trustedtime::onTimeSynced(&tv);
}

int main() {
  // The fast chip sets the clock, and raises the floor with it.
  boot(ESP_RST_POWERON, FAST);
  assert(clockNow == FAST && storedFloor == FAST && storedClock == 0);

  // Without an answer nothing moves back, nor with one that is no date.
  completed = false;
  assert(!trustedtime::syncNow(200));
  sntpAnswers(1000);
  sntpAnswers(4102444800LL);
  assert(storedFloor == FAST && storedClock == 0);
  // A clock merely found behind does not move the baseline back either.
  clockNow = UTC;
  trustedtime::note();
  assert(storedFloor == FAST && storedClock == 0);

  // An answer corrects the clock; loans still see the latest time the reader has seen.
  sntpAnswers(UTC + 30);
  assert(storedClock == UTC + 30 && storedFloor == FAST);
  assert(trustedtime::trustedNow() == FAST);

  // The restart that ends the sync, with the chip set: the Home's snapshot is 2 s old.
  clockNow = UTC + 32;
  boot(ESP_RST_SW, UTC + 32);
  assert(clockNow == UTC + 32 && trustedtime::wallNow() == UTC + 32);
  assert(trustedtime::trustedNow() == FAST);

  // The X3 cuts its power in sleep: a wake is a cold boot, and starts from the chip.
  clockNow = UTC + 600;
  trustedtime::note();
  assert(storedClock == UTC + 600);
  boot(ESP_RST_POWERON, UTC + 1200);
  assert(clockNow == UTC + 1200 && storedClock == UTC + 1200 && storedFloor == FAST);

  // A chip behind the last time seen is still overruled.
  boot(ESP_RST_POWERON, UTC);
  assert(clockNow == UTC + 1200 && trustedtime::wallNow() == 0);

  // A second answer may move the baseline back again.
  sntpAnswers(UTC + 700);
  assert(storedClock == UTC + 700 && storedFloor == FAST);

  // Real time passes the floor: a single value serves again.
  clockNow = FAST + 60;
  trustedtime::note();
  assert(storedFloor == FAST + 60 && storedClock == 0);
  assert(trustedtime::trustedNow() == FAST + 60);
}
'''


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="trusted-time-test-") as directory:
        work = Path(directory)
        for name, content in STUBS.items():
            (work / name).parent.mkdir(parents=True, exist_ok=True)
            (work / name).write_text(content)
        (work / "check.cpp").write_text(CHECK)
        subprocess.run([
            "c++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
            f"-I{work}", f"-I{ROOT / 'lib/TrustedTime'}",
            str(ROOT / "lib/TrustedTime/TrustedTime.cpp"), str(work / "check.cpp"),
            "-o", str(work / "check"),
        ], check=True)
        subprocess.run([str(work / "check")], check=True)
        (work / "fast_rtc_check.cpp").write_text(FAST_RTC_CHECK)
        subprocess.run([
            "c++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
            f"-I{work}", f"-I{ROOT / 'lib/TrustedTime'}",
            str(work / "fast_rtc_check.cpp"), "-o", str(work / "fast_rtc_check"),
        ], check=True)
        subprocess.run([str(work / "fast_rtc_check")], check=True)
    print("TrustedTime clock and timezone checks passed")
