#pragma once
#include <GfxRenderer.h>

#include <cstddef>

#include "ScreenshotInfo.h"

class ScreenshotUtil {
 public:
  static void takeScreenshot(GfxRenderer& renderer);
  static bool saveFramebufferAsBmp(const char* filename, const uint8_t* framebuffer, int width, int height);

  // The framebuffer as a 1-bit BMP turned upright, as screenshots are, handed to write a
  // row at a time: one row of memory, never a second framebuffer. False when write
  // refuses a part or the row cannot be allocated.
  using BmpWrite = bool (*)(void* context, const uint8_t* bytes, size_t size);
  static size_t framebufferBmpSize(int width, int height);
  static bool writeFramebufferBmp(const uint8_t* framebuffer, int width, int height, BmpWrite write, void* context);

 private:
  static void buildFilename(const ScreenshotInfo& info, char* buf, size_t bufSize);
};
