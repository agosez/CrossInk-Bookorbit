#pragma once

#include "AppCapabilities.h"

#if CROSSINK_APP_HOME_WIFI

#include <string>

class Activity;
class GfxRenderer;

// Wi-Fi at Home (Settings > System > Wi-Fi at Home, SETTINGS.wifiAtHome).
//
// On Home and the other screens that opt in (Activity::allowsHomeWifi), the radio joins
// a saved network in the background, the way SavedWifiConnect::connect() does but one
// step per main-loop pass, so nothing waits on it: the last network joined (with one
// retry), then the other saved networks a scan finds, strongest first. A failed round
// retries after 30 s, doubling up to 10 min. While connected the web page answers
// (HomeWebServer) and screens that need Wi-Fi reuse the connection.
//
// The radio goes off when a book opens, when the device sleeps, and after 10 minutes on
// those screens without a button press; any press brings it back. A screen that runs its
// own network (File Transfer, the catalog, a sync) is handed the radio as it is, and
// Wi-Fi at Home takes it back, or rejoins, once one of its screens is current again.
namespace HomeWifi {

// The main loop, every pass: follows the current screen and advances the join.
void tick();
// Any button press or touch.
void onUserInput();
// ActivityManager, as a screen becomes current (before a new one's onEnter(), or before
// a parent's result handler on the way back): a book stops the radio, and a screen that
// runs its own network gets the radio and port 80 free.
void onActivityEntering(const Activity& activity);
// Sleep, or a book: the web page and the radio off. The next opted-in screen rejoins.
void stop();
// A book is about to open: while connected, the book's BookOrbit position is pulled
// first and taken when that save is the newer one, so the reader opens there. Blocks for
// the request; the radio goes off right after, as the reader becomes current.
void beforeOpeningBook(GfxRenderer& renderer, const std::string& path);
// Settings > System > Wi-Fi Networks closed after a manual join. True when Wi-Fi at Home
// takes the connection over, so the caller leaves the radio on.
bool keepManualConnection();

// Joined and serving the web page: the status bar shows the Wi-Fi icon.
bool isConnected();
// An upload is arriving: keep the device awake and the main loop at full speed.
bool keepsDeviceAwake();

}  // namespace HomeWifi

#endif
