#include "HomeWebServer.h"

#if CROSSINK_APP_HOME_WIFI

#include <ESPmDNS.h>
#include <Logging.h>
#include <Memory.h>

#include <memory>

#include "CrossPointWebServer.h"
#include "WifiUtils.h"

namespace {
// Heap-owned because it lives only while Wi-Fi at Home is connected: the server and its
// WebSocket buffers are handed back the moment a book opens.
std::unique_ptr<CrossPointWebServer> server;

// The batch the File Transfer screen runs per main-loop pass (CrossPointWebServerActivity).
constexpr int REQUESTS_PER_LOOP = 64;
}  // namespace

void HomeWebServer::start() {
  if (server) return;
  server = makeUniqueNoThrow<CrossPointWebServer>();
  if (!server) {
    LOG_ERR("HOMEWEB", "OOM: web server");
    return;
  }
  server->begin();
  if (!server->isRunning()) {
    LOG_ERR("HOMEWEB", "Web server did not start");
    server.reset();
    return;
  }
  MDNS.end();
  if (MDNS.begin(MDNS_HOSTNAME)) {
    LOG_INF("HOMEWEB", "Web page at http://%s.local/ and http://%s/", MDNS_HOSTNAME, WiFi.localIP().toString().c_str());
  } else {
    LOG_ERR("HOMEWEB", "mDNS did not start; web page at http://%s/ only", WiFi.localIP().toString().c_str());
  }
}

void HomeWebServer::stop() {
  if (!server) return;
  if (server->isTransferInProgress()) LOG_INF("HOMEWEB", "Stopping with an upload unfinished");
  server->stop();
  server.reset();
  MDNS.end();
  LOG_INF("HOMEWEB", "Web page stopped");
}

void HomeWebServer::loop() {
  if (!server) return;
  for (int i = 0; i < REQUESTS_PER_LOOP && server->isRunning(); i++) {
    server->handleClient();
  }
}

bool HomeWebServer::isRunning() { return server && server->isRunning(); }

bool HomeWebServer::isTransferInProgress() { return server && server->isTransferInProgress(); }

#endif
