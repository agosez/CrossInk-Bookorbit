#pragma once

#include <WiFi.h>

#include <string>
#include <vector>

struct WifiCredential;

// Joins a saved Wi-Fi network with no UI. connect() blocks, for the BookOrbit sync that
// runs behind the sleep screen; HomeWifi drives the same steps from the main loop without
// blocking. WifiSelectionActivity does the same with its screens: the last network joined
// first, then any other saved network a scan finds, strongest first.
namespace SavedWifiConnect {

// Polled while waiting on the radio; returning true abandons the attempt at once.
using StopCheck = bool (*)();

bool connect(StopCheck shouldStop);

// Takes the radio down, handing back the heap Wi-Fi holds.
void disconnect();

// The steps connect() is made of.

// Brings the radio up in station mode at full CPU speed, named LittleLibrary-<MAC>.
// Home drops the CPU to its idle speed after a second without input, and a radio
// started at that speed fails to join on the device. False on low memory.
bool startStation();
// Starts joining one saved network; poll WiFi.status() for the outcome.
void beginJoin(const WifiCredential& credential);
// A status that means this join will not succeed, so the next network can be tried.
bool isJoinFailure(wl_status_t status);
// From a finished scan of `found` networks: the saved ones, strongest first, leaving
// out `skipSsid` (already tried). Frees the scan results.
void savedNetworksFromScan(int found, const std::string& skipSsid, std::vector<std::string>& out);

}  // namespace SavedWifiConnect
