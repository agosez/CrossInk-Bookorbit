#ifdef SIMULATOR

#include "BookOrbitSyncSimHooks.h"

#include <Logging.h>

#include <cstdlib>
#include <cstring>

namespace BookOrbitSyncSimHooks {

Choice scriptedChoice() {
  const char* choice = std::getenv("CROSSINK_SIM_BOOKORBIT_CHOICE");
  if (choice == nullptr) return Choice::None;
  LOG_INF("BookOrbit", "Simulator scripted choice: %s", choice);
  return std::strcmp(choice, "upload") == 0 ? Choice::Upload : Choice::Apply;
}

bool updateScripted() { return std::getenv("CROSSINK_SIM_BOOKORBIT_UPDATE") != nullptr; }

bool runScripted() { return std::getenv("CROSSINK_SIM_BOOKORBIT_QUIT_AFTER_SYNC") != nullptr; }

bool downloadScripted() { return std::getenv("CROSSINK_SIM_BOOKORBIT_DOWNLOAD") != nullptr; }

void endRunIfScripted(const char* what, const int value) {
  if (!runScripted()) return;
  if (value < 0) {
    LOG_INF("BookOrbit", "Simulator sync scenario finished (%s)", what);
  } else {
    LOG_INF("BookOrbit", "Simulator sync scenario finished (%s=%d)", what, value);
  }
  std::_Exit(0);
}

}  // namespace BookOrbitSyncSimHooks

#endif
