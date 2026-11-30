#pragma once

#include "AppCapabilities.h"

#if CROSSINK_APP_HOME_WIFI

// The device's web page (file manager, Calibre plugin, WebDAV) while Wi-Fi at Home is
// connected outside a book: http://library.local/ and the device's IP. HomeWifi starts
// and stops it; the main loop calls loop() to answer requests between screen work.
namespace HomeWebServer {

// Starts the server and mDNS on the joined network. Safe to call while running.
void start();
// Stops the server and mDNS. An unfinished upload is dropped and its partial file removed.
void stop();
// Answers a batch of waiting requests.
void loop();

bool isRunning();
// A file is still arriving: the main loop keeps the device awake and polls at full speed.
bool isTransferInProgress();

}  // namespace HomeWebServer

#endif
