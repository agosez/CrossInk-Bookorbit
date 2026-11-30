#!/usr/bin/env python3
"""Patch the fetched crossink-simulator package with shims the firmware needs.

The simulator package (lib_deps: uxjulia/crossink-simulator) trails the
firmware's HAL surface. Until the fixes land upstream, a cold build — CI, or a
fresh checkout — needs these shims applied to the fetched copy under
.pio/libdeps/<env>/simulator/. Each patch checks for its own marker first, so
the script is idempotent and turns into a no-op as upstream catches up.

Usage: python3 test/integration/ci/patch_simulator_package.py [env...]
       (default env: simulator)

Run `pio pkg install -e <env>` first so the package exists.
"""

from __future__ import annotations

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]

HALCLOCK_METHODS = """\
  bool hasCurrentTime() const { return true; }
  bool formatCurrentTime(char *buf, size_t bufSize, uint8_t, bool use12Hour) const {
    if (!buf || bufSize == 0) return false;
    time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);
    strftime(buf, bufSize, use12Hour ? "%I:%M" : "%H:%M", &t);
    return true;
  }
  bool syncSystemTimeFromNTP() { return false; }
"""

# Added with the CrossInk v1.6.1 alignment: status bars can hold a clock and a
# date, which the fork offers on every board. Patched on their own so a copy
# that already carries the methods above still gets them.
HALCLOCK_DISPLAY_METHODS = """\
  bool canDisplayTime() const { return true; }
  bool formatCurrentDate(char *buf, size_t bufSize,
                         uint8_t utcOffsetQuarterHoursBiased = 48,
                         DateFormat dateFormat = MONTH_DAY_YEAR_LONG,
                         char numericSeparator = '/') const {
    return formatDate(buf, bufSize, utcOffsetQuarterHoursBiased, dateFormat,
                      numericSeparator);
  }
"""

FIRMWARE_FLASH_STUBS = """\
Result validateOpenImageFile(HalFile &, size_t) {
  LOG_DBG(
      "FLASH",
      "[SIM] Firmware image validation is disabled in the native simulator");
  return Result::WRITE_FAIL;
}

Result flashValidatedFile(HalFile &, ProgressCb onProgress, void *ctx) {
  LOG_DBG("FLASH",
          "[SIM] Firmware flashing is not supported in the native simulator");
  if (onProgress)
    onProgress(1, 1, ctx);
  return Result::WRITE_FAIL;
}

uint16_t runningPartitionChipId() { return 0xFFFF; }

"""


# Replaces the package's OTA check, which always reports no update, with one that
# CROSSINK_SIM_LATEST_RELEASE drives: a release tag, "none" (no release for this device)
# or "fail" (the request fails). Unset, it still reports no update. The update popup
# scenarios (scenarios/updates.py) use it for the sleep sync's quiet check and for the
# updater the popup's Download restarts into.
OTA_CHECK = """\
#include <cstdlib>
#include <cstring>

#include "network/FirmwareVersion.h"

// CROSSINK_SIM_LATEST_RELEASE stands in for GitHub's latest release.
bool OtaUpdater::isUpdateNewer() const {
#if __has_include(<AppVersion.h>)
  return updateAvailable &&
         firmware_version::compare(latestVersion.c_str(), AppVersion::version()) > 0;
#else
  return false;
#endif
}
const std::string &OtaUpdater::getLatestVersion() const { return latestVersion; }

OtaUpdater::OtaUpdaterError OtaUpdater::checkForUpdate() {
  updateAvailable = false;
  latestVersion.clear();
  const char *release = getenv("CROSSINK_SIM_LATEST_RELEASE");
  if (release == nullptr || *release == '\\0' || strcmp(release, "none") == 0) {
    LOG_DBG("OTA", "[SIM] OTA check is non-destructive; reporting no update");
    return NO_UPDATE;
  }
  if (strcmp(release, "fail") == 0) return HTTP_ERROR;
  latestVersion = release;
  updateAvailable = true;
  return OK;
}

"""


def replace_ota_check(text: str) -> str:
    start = text.find("bool OtaUpdater::isUpdateNewer() const { return false; }")
    end = text.find("#ifdef CROSSINK_VERSION\nOtaUpdater::OtaUpdaterError\nOtaUpdater::installUpdate")
    if start < 0 or end < start:
        return text
    return text[:start] + OTA_CHECK + text[end:]


def patch(path: Path, marker: str | tuple[str, ...], transform) -> bool:
    """Apply ``transform`` unless ``marker`` is already present. True = changed.

    Pass several markers when upstream may carry the same fix in its own words.
    """
    text = path.read_text()
    markers = (marker,) if isinstance(marker, str) else marker
    if any(m in text for m in markers):
        return False
    updated = transform(text)
    if updated == text:
        raise SystemExit(f"anchor not found in {path}; upstream layout changed, "
                         "update this patcher")
    path.write_text(updated)
    return True


def patch_env(env: str) -> None:
    src = ROOT / ".pio" / "libdeps" / env / "simulator" / "src"
    if not src.is_dir():
        raise SystemExit(f"{src} missing; run `pio pkg install -e {env}` first")

    changed = []

    # 1. HalClock: the firmware's status bar and BookOrbit sync ask the wall
    #    clock through these; the host clock is always available.
    if patch(src / "HalClock.h", "syncSystemTimeFromNTP", lambda t: t.replace(
            "#include <cstdint>",
            "#include <cstdint>\n#include <ctime>", 1).replace(
            "  bool syncFromNTP();\n",
            "  bool syncFromNTP();\n" + HALCLOCK_METHODS, 1)):
        changed.append("HalClock methods")
    if patch(src / "HalClock.h", "canDisplayTime", lambda t: t.replace(
            "  bool syncFromNTP();\n",
            "  bool syncFromNTP();\n" + HALCLOCK_DISPLAY_METHODS, 1)):
        changed.append("HalClock display methods")

    # 2. startDeepSleep grew a keepPowerLatched flag (battery-latch boards);
    #    meaningless on a host, accepted and ignored.
    if patch(src / "HalPowerManager.h", "keepPowerLatched", lambda t: t.replace(
            "void startDeepSleep(HalGPIO &gpio) const;",
            "void startDeepSleep(HalGPIO &gpio, bool keepPowerLatched = false) const;", 1)):
        patch(src / "HalPowerManager.cpp", "startDeepSleep(HalGPIO &gpio, bool", lambda t: t.replace(
            "void HalPowerManager::startDeepSleep(HalGPIO &gpio) const {",
            "void HalPowerManager::startDeepSleep(HalGPIO &gpio, bool) const {", 1))
        changed.append("startDeepSleep(keepPowerLatched)")

    # 3. OTA flashing entry points the firmware links against; the simulator
    #    only ever reports "not supported".
    if patch(src / "simulator_firmware.cpp", "validateOpenImageFile", lambda t: t.replace(
            "namespace firmware_flash {",
            "class HalFile;\n\nnamespace firmware_flash {", 1).replace(
            "const char *resultName(Result r) {",
            FIRMWARE_FLASH_STUBS + "const char *resultName(Result r) {", 1)):
        changed.append("firmware_flash stubs")

    # 4. The firmware starts Wi-Fi scans asynchronously and treats anything but
    #    WIFI_SCAN_RUNNING (-1) as a failed start; the results are then read
    #    from scanComplete(), which already reports the fake networks.
    #    Upstream 4586bee fixes it too, spelled differently; the file defines
    #    WIFI_SCAN_RUNNING either way, so the name alone cannot be the marker.
    if patch(src / "WiFi.h", ("return -1; // WIFI_SCAN_RUNNING", "return async ? -1 :"), lambda t: t.replace(
            "    (void)async;\n    (void)show_hidden;",
            "    if (async)\n      return -1; // WIFI_SCAN_RUNNING\n    (void)show_hidden;", 1)):
        changed.append("async scanNetworks")

    # 5. CrossInk v2.0.0's web server times out idle WebSocket clients and sizes
    #    its per-client table with the real library's WEBSOCKETS_SERVER_CLIENT_MAX,
    #    which the simulator's stand-in header does not define (its client loop
    #    itself is device-only).
    if patch(src / "WebSocketsServer.h", "WEBSOCKETS_SERVER_CLIENT_MAX", lambda t: t.replace(
            '#include "WString.h"\n',
            '#include "WString.h"\n\n#ifndef WEBSOCKETS_SERVER_CLIENT_MAX\n'
            '#define WEBSOCKETS_SERVER_CLIENT_MAX 5\n#endif\n', 1)):
        changed.append("WebSockets client limit")

    # 6. The OTA check the update popup scenarios steer (OTA_CHECK above).
    if patch(src / "simulator_ota.cpp", "CROSSINK_SIM_LATEST_RELEASE", replace_ota_check):
        changed.append("OTA check from CROSSINK_SIM_LATEST_RELEASE")

    if changed:
        print(f"[{env}] patched: {', '.join(changed)}")
    else:
        print(f"[{env}] package already carries every shim (upstream caught up?)")


def main() -> int:
    for env in sys.argv[1:] or ["simulator"]:
        patch_env(env)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
