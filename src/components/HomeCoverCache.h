#pragma once

#include <Bitmap.h>
#include <FreeInkUICore.h>
#include <HalStorage.h>
#include <Memory.h>

#include <array>
#include <string>

class GfxRenderer;

// Screen-lifetime thumbnail decoding and PSRAM region snapshots.
class HomeCoverCache {
 public:
  static constexpr size_t MAX_COVERS = 7;
  explicit HomeCoverCache(GfxRenderer& renderer) : renderer(renderer) {}
  void begin();
  void prepare();
  void invalidate();
  void invalidate(size_t index);
  bool paint(freeink::ui::Rect rect, size_t index, const std::string& path);

 private:
  struct CachedCover {
    freeink::ui::Rect rect{};
    size_t offset = 0;
    size_t bytes = 0;
    bool valid = false;
  };
  HeapByteBuffer coverCache;
  std::array<CachedCover, MAX_COVERS> cachedCovers{};
  size_t coverCacheCapacity = 0;
  size_t coverCacheUsed = 0;
  int coverCacheOrientation = -1;
  bool coverCacheInverted = false;

  HalFile coverFile;
  Bitmap coverBitmap{coverFile};
  GfxRenderer& renderer;
};

// The BookOrbit Home's covers, keyed by cover file and slot rather than by index: the
// same thumb can sit in a different slot on another page. Painted regions are copied
// once into one PSRAM block for the Home's lifetime, so a repaint (page turn, return
// from a menu) skips the SD read and BMP decode. Only real covers are kept: the book
// icon a missing thumb gets is cheap, and the thumb may appear a moment later.
// No PSRAM, or a full block, simply draws uncached.
class KeyedCoverCache {
 public:
  static constexpr size_t MAX_ENTRIES = 32;
  explicit KeyedCoverCache(GfxRenderer& renderer) : renderer(renderer) {}
  // Allocates the block; a second call keeps what is cached.
  void begin();
  void release();
  // Paints the region cached for (key, slot), if any.
  bool restore(uint32_t key, const freeink::ui::Rect& slot);
  // Keeps `region`, just painted, for (key, slot).
  void store(uint32_t key, const freeink::ui::Rect& slot, const freeink::ui::Rect& region);
  static uint32_t keyFor(const char* path, bool variant);

 private:
  struct Entry {
    uint32_t key = 0;
    freeink::ui::Rect slot{};
    freeink::ui::Rect region{};
    size_t offset = 0;
    size_t bytes = 0;
  };
  bool usable();
  HeapByteBuffer block;
  std::array<Entry, MAX_ENTRIES> entries{};
  size_t entryCount = 0;
  size_t capacity = 0;
  size_t used = 0;
  int orientation = -1;
  bool inverted = false;
  GfxRenderer& renderer;
};
