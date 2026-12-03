#pragma once

#include <cstdint>
#include <string>

#include "activities/Activity.h"

struct Rect;

/**
 * The offer that ends a BookOrbit sync whose server knows the book but not this copy of it
 * (BookOrbitSyncEngine::documentIncompatible()): download the library's copy over this one,
 * or keep reading this one.
 *
 * Update restarts into the catalog's network boot, which downloads over the file and reopens
 * it; it never returns here. Declining, or an update that cannot start, finishes the offer
 * and BookOrbitSyncActivity ends the sync. Without the book to download (bookId 0) there is
 * only the way back.
 */
class BookOrbitBookUpdateOfferActivity final : public Activity {
 public:
  BookOrbitBookUpdateOfferActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string epubPath,
                                   int64_t bookId);

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool isReaderActivity() const override { return true; }
  bool allowPowerAsConfirmInReaderMode() const override { return true; }

 private:
  std::string epubPath;
  int64_t bookId;

  bool canUpdate() const { return bookId != 0; }
  Rect headerBandRect() const;
  void startUpdate();
};
