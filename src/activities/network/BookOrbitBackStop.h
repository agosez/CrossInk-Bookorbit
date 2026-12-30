#pragma once

#include <BookOrbitServer.h>

#include "MappedInputManager.h"
#include "components/TouchHeaderBackButton.h"

/**
 * Lets Back, or the header's back button on touch devices, stop the BookOrbit requests made
 * while it lives. They block the loop task, so this polls the input itself. Back acts on its
 * release, which would otherwise reach the screen that comes next, and only when it was pressed
 * here too: a long press on Back can be what started the sync.
 */
class BookOrbitBackStop {
 public:
  // header: where the screen draws its back button.
  BookOrbitBackStop(MappedInputManager& input, const Rect& header) : input(input), header(header) {}

  bool stopped() const { return operation.stopped(); }

 private:
  static bool pressed(void* context) {
    auto& self = *static_cast<BookOrbitBackStop*>(context);
    self.input.update();
    if (self.input.wasPressed(MappedInputManager::Button::Back)) self.backDown = true;
    return (self.backDown && self.input.wasReleased(MappedInputManager::Button::Back)) ||
           TouchHeaderBackButton::wasTapped(self.input, self.header);
  }

  MappedInputManager& input;
  Rect header;
  bool backDown = false;
  BookOrbitServer::Operation operation{&BookOrbitBackStop::pressed, this};
};
