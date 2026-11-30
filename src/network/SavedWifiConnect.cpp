#include "SavedWifiConnect.h"

#include <Arduino.h>
#include <HalPowerManager.h>
#include <HalStorage.h>
#include <Logging.h>
#include <WiFi.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

#include "WifiCredentialStore.h"
#include "WifiUtils.h"

namespace {
// Where the last network answered: its SSID, access point and channel. Read once per
// boot, rewritten only when a join lands somewhere else (a new router or channel).
struct JoinHint {
  static constexpr uint32_t MAGIC = 0x31484A57;  // "WJH1"
  uint32_t magic = 0;
  char ssid[33] = {};
  uint8_t bssid[6] = {};
  uint8_t channel = 0;
};
constexpr const char* JOIN_HINT_PATH = "/.crosspoint/wifi_join_hint.bin";
JoinHint joinHint;
bool joinHintLoaded = false;
bool lastJoinWasFast = false;

JoinHint& loadedJoinHint() {
  if (joinHintLoaded) return joinHint;
  joinHintLoaded = true;
  HalFile file;
  if (Storage.exists(JOIN_HINT_PATH) && Storage.openFileForRead("WIFI", JOIN_HINT_PATH, file)) {
    JoinHint read;
    if (file.read(reinterpret_cast<uint8_t*>(&read), sizeof(read)) == static_cast<int>(sizeof(read)) &&
        read.magic == JoinHint::MAGIC && read.channel > 0 && read.ssid[sizeof(read.ssid) - 1] == '\0') {
      joinHint = read;
    }
    file.close();
  }
  return joinHint;
}

void saveJoinHint() {
  HalFile file;
  if (!Storage.openFileForWrite("WIFI", JOIN_HINT_PATH, file)) {
    LOG_ERR("WIFI", "Could not save the fast-join hint");
    return;
  }
  const size_t written = file.write(reinterpret_cast<const uint8_t*>(&joinHint), sizeof(joinHint));
  file.close();
  if (written != sizeof(joinHint)) LOG_ERR("WIFI", "Fast-join hint write came up short");
}

void forgetJoinHint() {
  joinHint = JoinHint{};
  if (Storage.exists(JOIN_HINT_PATH)) Storage.remove(JOIN_HINT_PATH);
}

// WifiSelectionActivity's own figures: its auto-connect timeout, and the heap below
// which bringing the Wi-Fi driver up panics inside the SDK.
constexpr unsigned long JOIN_TIMEOUT_MS = 7000;
constexpr uint32_t MIN_FREE_HEAP_TO_START_WIFI = 60U * 1024U;
constexpr uint32_t MIN_MAX_ALLOC_TO_START_WIFI = 24U * 1024U;
constexpr unsigned long SCAN_TIMEOUT_MS = 10000;
constexpr unsigned long POLL_MS = 50;

bool joinOnce(const WifiCredential& credential, const SavedWifiConnect::StopCheck shouldStop) {
  SavedWifiConnect::beginJoin(credential);

  const unsigned long start = millis();
  wl_status_t status = WiFi.status();
  while (millis() - start < JOIN_TIMEOUT_MS && !shouldStop()) {
    status = WiFi.status();
    if (status == WL_CONNECTED) {
      LOG_INF("WIFI", "Joined %s (rssi=%d, %lums)", credential.ssid.c_str(), WiFi.RSSI(), millis() - start);
      // Next time, the network that answered here is the first one tried.
      WIFI_STORE.setLastConnectedSsid(credential.ssid);
      SavedWifiConnect::noteJoinResult(true);
      return true;
    }
    if (SavedWifiConnect::isJoinFailure(status)) break;
    delay(POLL_MS);
  }
  if (shouldStop()) {
    LOG_INF("WIFI", "Stopped joining %s after %lums", credential.ssid.c_str(), millis() - start);
  } else {
    LOG_INF("WIFI", "Could not join %s (status=%d, %lums)", credential.ssid.c_str(), static_cast<int>(status),
            millis() - start);
  }
  WiFi.disconnect();
  return false;
}

// A fast join that fails (the router moved channel, or another access point answers
// now) is tried again at once the slow way.
bool join(const WifiCredential& credential, const SavedWifiConnect::StopCheck shouldStop) {
  if (joinOnce(credential, shouldStop)) return true;
  if (!SavedWifiConnect::noteJoinResult(false) || shouldStop()) return false;
  LOG_INF("WIFI", "Fast join of %s failed; scanning every channel", credential.ssid.c_str());
  return joinOnce(credential, shouldStop);
}

// Saved networks the scan can see, strongest first, leaving out `skipSsid`.
bool scanSavedNetworks(const std::string& skipSsid, const SavedWifiConnect::StopCheck shouldStop,
                       std::vector<std::string>& out) {
  WiFi.disconnect();
  delay(100);
  if (WiFi.scanNetworks(true) != WIFI_SCAN_RUNNING) {
    LOG_ERR("WIFI", "Background scan did not start");
    return false;
  }
  const unsigned long start = millis();
  int found = WiFi.scanComplete();
  while (found == WIFI_SCAN_RUNNING) {
    if (shouldStop() || millis() - start >= SCAN_TIMEOUT_MS) {
      WiFi.scanDelete();
      return false;
    }
    delay(POLL_MS);
    found = WiFi.scanComplete();
  }
  if (found < 0) {
    LOG_INF("WIFI", "Background scan failed (%d)", found);
    return false;
  }

  SavedWifiConnect::savedNetworksFromScan(found, skipSsid, out);
  return true;
}
}  // namespace

bool SavedWifiConnect::connect(const StopCheck shouldStop) {
  if (WiFi.status() == WL_CONNECTED) return true;
  if (WIFI_STORE.getCredentialCount() == 0) {
    LOG_INF("WIFI", "No saved network to join in the background");
    return false;
  }
  if (!startStation()) return false;

  const std::string lastSsid = WIFI_STORE.getLastConnectedSsid();
  if (!lastSsid.empty()) {
    const auto credential = WIFI_STORE.findCredential(lastSsid);
    if (credential && join(*credential, shouldStop)) return true;
  }
  if (shouldStop()) return false;

  std::vector<std::string> visible;
  if (!scanSavedNetworks(lastSsid, shouldStop, visible)) return false;
  for (const std::string& ssid : visible) {
    if (shouldStop()) return false;
    const auto credential = WIFI_STORE.findCredential(ssid);
    if (credential && join(*credential, shouldStop)) return true;
  }
  LOG_INF("WIFI", "No saved network joined in the background (%u visible)", static_cast<unsigned>(visible.size()));
  return false;
}

void SavedWifiConnect::disconnect() {
  // No SNTP stop here: syncSystemTimeFromNTP() releases the client before it returns.
  WiFi.disconnect(false);
  delay(100);
  WiFi.mode(WIFI_OFF);
  delay(100);
}

bool SavedWifiConnect::startStation() {
  if (WiFi.getMode() == WIFI_OFF &&
      (ESP.getFreeHeap() < MIN_FREE_HEAP_TO_START_WIFI || ESP.getMaxAllocHeap() < MIN_MAX_ALLOC_TO_START_WIFI)) {
    LOG_ERR("WIFI", "Refusing to start WiFi on low memory: free=%u maxAlloc=%u", ESP.getFreeHeap(),
            ESP.getMaxAllocHeap());
    return false;
  }
  // Full CPU speed before the radio starts: setPowerSaving() keeps it there from now on
  // because Wi-Fi is up, but it cannot undo a radio already started slow.
  powerManager.setPowerSaving(false);

  WiFi.persistent(false);  // WifiCredentialStore owns the credentials; keep the SDK's NVS copy out of it
  if (!WiFi.mode(WIFI_STA)) {
    LOG_ERR("WIFI", "Failed to set station mode for a background join");
    return false;
  }
  // The name routers show, as WifiSelectionActivity sets it.
  uint8_t mac[6] = {};
  WiFi.macAddress(mac);
  char hostname[ROUTER_HOSTNAME_SIZE];
  formatRouterHostname(hostname, mac);
  WiFi.setHostname(hostname);
  return true;
}

void SavedWifiConnect::beginJoin(const WifiCredential& credential) {
  LOG_INF("WIFI", "Joining saved network %s in the background", credential.ssid.c_str());
  if (!WiFi.disconnect(false, false, 1000)) {
    LOG_DBG("WIFI", "Disconnect before begin timed out; continuing with begin");
  }
  delay(100);
  const JoinHint& hint = loadedJoinHint();
  lastJoinWasFast = hint.magic == JoinHint::MAGIC && credential.ssid == hint.ssid;
#ifndef SIMULATOR
  if (lastJoinWasFast) {
    // Straight to the access point that answered last time, on its channel.
    LOG_DBG("WIFI", "Fast join on channel %u", static_cast<unsigned>(hint.channel));
    WiFi.setScanMethod(WIFI_FAST_SCAN);
    WiFi.begin(credential.ssid.c_str(), credential.password.empty() ? nullptr : credential.password.c_str(),
               hint.channel, hint.bssid, true);
    return;
  }
#endif
  WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
  WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
  if (credential.password.empty()) {
    WiFi.begin(credential.ssid.c_str());
  } else {
    WiFi.begin(credential.ssid.c_str(), credential.password.c_str());
  }
}

bool SavedWifiConnect::noteJoinResult(const bool joined) {
  const bool wasFast = lastJoinWasFast;
  lastJoinWasFast = false;
  if (!joined) {
    if (wasFast) forgetJoinHint();
    return wasFast;
  }
  const int32_t channel = WiFi.channel();
  const uint8_t* bssid = WiFi.BSSID();
  const String ssid = WiFi.SSID();
  if (channel <= 0 || channel > 255 || bssid == nullptr || ssid.length() == 0 || ssid.length() >= 33) return false;
  JoinHint& hint = loadedJoinHint();
  if (hint.magic == JoinHint::MAGIC && hint.channel == channel && memcmp(hint.bssid, bssid, sizeof(hint.bssid)) == 0 &&
      strcmp(hint.ssid, ssid.c_str()) == 0) {
    return false;  // unchanged: no SD write
  }
  hint.magic = JoinHint::MAGIC;
  strlcpy(hint.ssid, ssid.c_str(), sizeof(hint.ssid));
  memcpy(hint.bssid, bssid, sizeof(hint.bssid));
  hint.channel = static_cast<uint8_t>(channel);
  saveJoinHint();
  return false;
}

bool SavedWifiConnect::isJoinFailure(const wl_status_t status) {
  if (status == WL_CONNECT_FAILED || status == WL_NO_SSID_AVAIL) return true;
#ifndef SIMULATOR
  return status == WL_CONNECTION_LOST;
#else
  return false;
#endif
}

void SavedWifiConnect::savedNetworksFromScan(const int found, const std::string& skipSsid,
                                             std::vector<std::string>& out) {
  struct VisibleNetwork {
    std::string ssid;
    int32_t rssi;
  };
  std::vector<VisibleNetwork> visible;
  visible.reserve(WIFI_STORE.getCredentialCount());
  for (int i = 0; i < found; i++) {
    char ssid[33];
    strlcpy(ssid, WiFi.SSID(i).c_str(), sizeof(ssid));
    if (ssid[0] == '\0' || skipSsid == ssid) continue;
    const int32_t rssi = WiFi.RSSI(i);
    const auto seen =
        std::find_if(visible.begin(), visible.end(), [&ssid](const VisibleNetwork& n) { return n.ssid == ssid; });
    if (seen != visible.end()) {
      seen->rssi = std::max(seen->rssi, rssi);
    } else if (WIFI_STORE.hasSavedCredential(ssid)) {
      visible.push_back({ssid, rssi});
    }
  }
  WiFi.scanDelete();
  std::sort(visible.begin(), visible.end(),
            [](const VisibleNetwork& a, const VisibleNetwork& b) { return a.rssi > b.rssi; });
  out.clear();
  out.reserve(visible.size());
  std::transform(visible.begin(), visible.end(), std::back_inserter(out),
                 [](VisibleNetwork& network) { return std::move(network.ssid); });
}
