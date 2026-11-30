#include "HomeWifi.h"

#if CROSSINK_APP_HOME_WIFI

#include <Arduino.h>
#include <Logging.h>
#include <TrustedTime.h>
#include <WiFi.h>

#include <algorithm>
#include <string>
#include <vector>

#include "BookOrbitCredentialStore.h"
#include "CrossPointSettings.h"
#include "HomeWebServer.h"
#include "SavedWifiConnect.h"
#include "WifiCredentialStore.h"
#include "WifiUtils.h"
#include "activities/Activity.h"
#include "activities/ActivityManager.h"
#include "activities/reader/bookorbit/BookOrbitRecentBooksSync.h"

namespace {
// SavedWifiConnect's figures for one join and one scan.
constexpr unsigned long JOIN_TIMEOUT_MS = 7000;
constexpr unsigned long SCAN_TIMEOUT_MS = 10000;
// A connection the driver has not recovered by itself in this long is dropped and rejoined.
constexpr unsigned long LOST_TIMEOUT_MS = 10000;
constexpr unsigned long FIRST_BACKOFF_MS = 30UL * 1000UL;
constexpr unsigned long MAX_BACKOFF_MS = 10UL * 60UL * 1000UL;
constexpr unsigned long IDLE_OFF_MS = 10UL * 60UL * 1000UL;

enum class State : uint8_t {
  Off,        // radio off; the next opted-in screen starts a join
  Joining,    // WiFi.begin() on candidates[next - 1]
  Scanning,   // async scan for the other saved networks
  Connected,  // joined; the web page runs on opted-in screens
  Backoff,    // a round failed; waits until retryAt
  IdleOff,    // 10 min without input; the next press rejoins
  Handed,     // a screen that runs its own network has the radio
};

State state = State::Off;
// The networks this round tries in order; `next` indexes the one to try after the current.
std::vector<std::string> candidates;
size_t next = 0;
bool scanned = false;
unsigned long deadline = 0;
unsigned long retryAt = 0;
unsigned long backoffMs = FIRST_BACKOFF_MS;
unsigned long lastInputAt = 0;
unsigned long lostSince = 0;

const char* stateName(const State s) {
  switch (s) {
    case State::Off:
      return "off";
    case State::Joining:
      return "joining";
    case State::Scanning:
      return "scanning";
    case State::Connected:
      return "connected";
    case State::Backoff:
      return "backoff";
    case State::IdleOff:
      return "idle-off";
    case State::Handed:
      return "handed";
  }
  return "?";
}

void setState(const State s) {
  if (state == s) return;
  const bool wasConnected = state == State::Connected;
  LOG_INF("HOMEWIFI", "%s -> %s", stateName(state), stateName(s));
  state = s;
  // The status bar's Wi-Fi icon follows the connection.
  if (wasConnected != (s == State::Connected)) activityManager.requestUpdate();
}

bool ownsRadio() { return state == State::Joining || state == State::Scanning || state == State::Connected; }

void radioOff() {
  HomeWebServer::stop();
  if (ownsRadio()) SavedWifiConnect::disconnect();
}

void fail(const char* why) {
  LOG_INF("HOMEWIFI", "%s; retrying in %lus", why, backoffMs / 1000UL);
  radioOff();
  retryAt = millis() + backoffMs;
  backoffMs = std::min(backoffMs * 2, MAX_BACKOFF_MS);
  setState(State::Backoff);
}

void connected() {
  lostSince = 0;
  backoffMs = FIRST_BACKOFF_MS;
  setState(State::Connected);
  LOG_INF("HOMEWIFI", "Joined %s (%s)", WiFi.SSID().c_str(), WiFi.localIP().toString().c_str());
  // Save times decide which position wins a sync: keep the clock right on every join.
  trustedtime::startSync();
}

// The next candidate, then the scan once the first ones are used up.
void tryNext() {
  while (next < candidates.size()) {
    const auto credential = WIFI_STORE.findCredential(candidates[next++]);
    if (!credential) continue;
    SavedWifiConnect::beginJoin(*credential);
    deadline = millis() + JOIN_TIMEOUT_MS;
    setState(State::Joining);
    return;
  }
  if (scanned) {
    fail("No saved network joined");
    return;
  }
  scanned = true;
  WiFi.disconnect();
  if (WiFi.scanNetworks(true) != WIFI_SCAN_RUNNING) {
    fail("Background scan did not start");
    return;
  }
  deadline = millis() + SCAN_TIMEOUT_MS;
  setState(State::Scanning);
}

void startRound() {
  if (hasActiveStationWifiConnection()) {
    // A screen that ran its own network left the station up: adopt it instead of
    // dropping and rejoining.
    connected();
    return;
  }
  if (WIFI_STORE.getCredentialCount() == 0) return;  // stays Off until a network is saved
  if (!SavedWifiConnect::startStation()) {
    fail("Radio did not start");
    return;
  }
  candidates.clear();
  next = 0;
  scanned = false;
  const std::string last = WIFI_STORE.getLastConnectedSsid();
  if (!last.empty()) {
    // The usual network gets one retry before the scan: the first join after the
    // radio starts sometimes times out on the device.
    candidates.push_back(last);
    candidates.push_back(last);
  }
  tryNext();
}

void advanceJoin() {
  const wl_status_t status = WiFi.status();
  if (status == WL_CONNECTED) {
    WIFI_STORE.setLastConnectedSsid(candidates[next - 1]);
    SavedWifiConnect::noteJoinResult(true);
    connected();
    return;
  }
  if (SavedWifiConnect::isJoinFailure(status) || static_cast<long>(millis() - deadline) >= 0) {
    LOG_INF("HOMEWIFI", "Could not join %s (status=%d)", candidates[next - 1].c_str(), static_cast<int>(status));
    WiFi.disconnect();
    // A failed fast join gets one plain retry before the next candidate.
    if (SavedWifiConnect::noteJoinResult(false)) --next;
    tryNext();
  }
}

void advanceScan() {
  const int found = WiFi.scanComplete();
  if (found == WIFI_SCAN_RUNNING) {
    if (static_cast<long>(millis() - deadline) >= 0) {
      WiFi.scanDelete();
      fail("Background scan timed out");
    }
    return;
  }
  if (found < 0) {
    fail("Background scan failed");
    return;
  }
  const std::string last = WIFI_STORE.getLastConnectedSsid();
  SavedWifiConnect::savedNetworksFromScan(found, last, candidates);
  next = 0;
  tryNext();
}

void watchConnection() {
  if (WiFi.status() == WL_CONNECTED) {
    lostSince = 0;
    HomeWebServer::start();
    return;
  }
  if (lostSince == 0) {
    lostSince = millis();
    HomeWebServer::stop();
    activityManager.requestUpdate();
    LOG_INF("HOMEWIFI", "Connection lost; waiting for the driver to reconnect");
  } else if (millis() - lostSince >= LOST_TIMEOUT_MS) {
    backoffMs = FIRST_BACKOFF_MS;
    fail("Connection did not come back");
  }
}

// The current screen opts in, with no book open underneath it.
bool onHomeScreens() { return activityManager.allowsHomeWifi(); }
}  // namespace

void HomeWifi::tick() {
  if (!SETTINGS.wifiAtHome) {
    if (ownsRadio()) {
      LOG_INF("HOMEWIFI", "Wi-Fi at Home switched off");
      radioOff();
    }
    if (state != State::Handed) setState(State::Off);
    return;
  }

  if (!onHomeScreens()) {
    if (activityManager.isReaderActivity()) {
      if (ownsRadio()) stop();
    } else if (ownsRadio()) {
      // A dialog or a network screen over Home: leave the radio as it is for it.
      HomeWebServer::stop();
      setState(State::Handed);
    }
    return;
  }

  if (state == State::Handed) {
    // Back from a screen that ran its own network: adopt its connection, or rejoin.
    setState(State::Off);
  }

  switch (state) {
    case State::Off:
      startRound();
      break;
    case State::Joining:
      advanceJoin();
      break;
    case State::Scanning:
      advanceScan();
      break;
    case State::Connected:
      watchConnection();
      break;
    case State::Backoff:
      if (static_cast<long>(millis() - retryAt) >= 0) startRound();
      break;
    case State::IdleOff:
    case State::Handed:
      break;
  }

  if (ownsRadio() && millis() - lastInputAt >= IDLE_OFF_MS && !HomeWebServer::isTransferInProgress()) {
    LOG_INF("HOMEWIFI", "No input for %lu min; Wi-Fi off until the next press", IDLE_OFF_MS / 60000UL);
    radioOff();
    setState(State::IdleOff);
  }

  if (state == State::Connected) HomeWebServer::loop();
}

void HomeWifi::onUserInput() {
  lastInputAt = millis();
  if (state == State::IdleOff) setState(State::Off);
}

void HomeWifi::onActivityEntering(const Activity& activity) {
  if (activity.isReaderActivity()) {
    stop();
  } else if (!activity.allowsHomeWifi()) {
    // Port 80 and the server's buffers go to the new screen; the radio stays as it is.
    HomeWebServer::stop();
    if (ownsRadio()) setState(State::Handed);
  }
}

void HomeWifi::stop() {
  radioOff();
  if (state != State::Off) setState(State::Off);
}

bool HomeWifi::keepManualConnection() {
  if (!SETTINGS.wifiAtHome || !hasActiveStationWifiConnection()) return false;
  connected();
  return true;
}

void HomeWifi::beforeOpeningBook(GfxRenderer& renderer, const std::string& path) {
  if (!isConnected() || !BOOKORBIT_STORE.hasCredentials()) return;
  // The web page's buffers go back to the heap before the TLS session takes its share.
  HomeWebServer::stop();
#if CROSSINK_APP_SYNC_RECENT_BOOKS
  BookOrbitRecentBooksSync::pullBeforeOpening(renderer, path);
#else
  (void)renderer;
  (void)path;
#endif
}

bool HomeWifi::isConnected() { return state == State::Connected && lostSince == 0; }

bool HomeWifi::keepsDeviceAwake() { return HomeWebServer::isTransferInProgress(); }

#endif
