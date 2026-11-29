#pragma once

#include <WiFi.h>

#include <cstdint>
#include <cstdio>

// Little Library's names on the network. The web page answers at http://library.local/,
// and routers list the reader as LittleLibrary-<MAC> instead of esp32-XXXXXXXXXXXX. The
// hotspot SSID (CrossPoint-Reader) and the USB product name stay upstream's on purpose.
constexpr char MDNS_HOSTNAME[] = "library";
constexpr char ROUTER_HOSTNAME_PREFIX[] = "LittleLibrary-";
constexpr size_t ROUTER_HOSTNAME_SIZE = sizeof(ROUTER_HOSTNAME_PREFIX) + 12;

inline void formatRouterHostname(char (&out)[ROUTER_HOSTNAME_SIZE], const uint8_t (&mac)[6]) {
  snprintf(out, sizeof(out), "%s%02X%02X%02X%02X%02X%02X", ROUTER_HOSTNAME_PREFIX, mac[0], mac[1], mac[2], mac[3],
           mac[4], mac[5]);
}

inline bool hasActiveStationWifiConnection() {
  return (WiFi.getMode() & WIFI_MODE_STA) && WiFi.status() == WL_CONNECTED && WiFi.localIP() != IPAddress(0, 0, 0, 0);
}
