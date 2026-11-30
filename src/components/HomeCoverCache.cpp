#include "HomeCoverCache.h"

#include <GfxRenderer.h>
#include <Logging.h>

#include <algorithm>

#include "UITheme.h"

namespace fui = freeink::ui;

void HomeCoverCache::begin() {
  // Cover regions do not overlap. Each may widen by one physical byte per row.
  coverCacheCapacity = renderer.getRegionByteSize(0, 0, renderer.getScreenWidth(), renderer.getScreenHeight()) +
                       MAX_COVERS * std::max(renderer.getScreenWidth(), renderer.getScreenHeight());
  coverCache = makePsramByteBufferNoThrow(coverCacheCapacity);
  if (!coverCache) {
#if defined(SIMULATOR)
    LOG_DBG("HOME", "PSRAM cover cache unavailable in simulator; rendering uncached");
#else
    LOG_ERR("HOME", "PSRAM cover cache unavailable (%u bytes); rendering uncached", unsigned(coverCacheCapacity));
#endif
    coverCacheCapacity = 0;
  }
}

void HomeCoverCache::invalidate() {
  coverCacheUsed = 0;
  cachedCovers.fill(CachedCover{});
}

void HomeCoverCache::invalidate(size_t index) {
  if (index < cachedCovers.size()) cachedCovers[index].valid = false;
}

void HomeCoverCache::prepare() {
  const int orientation = static_cast<int>(renderer.getOrientation());
  if (coverCacheOrientation != orientation || coverCacheInverted != bool(SETTINGS.screenInverted)) {
    invalidate();
    coverCacheOrientation = orientation;
    coverCacheInverted = SETTINGS.screenInverted;
  }
}

bool HomeCoverCache::paint(fui::Rect rect, size_t index, const std::string& path) {
  if (index >= cachedCovers.size()) return false;
  auto& cached = cachedCovers[index];
  if (coverCache && cached.valid && cached.rect.x == rect.x && cached.rect.y == rect.y &&
      cached.rect.width == rect.width && cached.rect.height == rect.height &&
      renderer.copyBufferToRegion(rect.x, rect.y, rect.width, rect.height, &coverCache[cached.offset], cached.bytes)) {
    return true;
  }
  cached.valid = false;
  bool drawn = false;
  if (!path.empty() && Storage.openFileForRead("HOME", path, coverFile)) {
    if (coverBitmap.parseHeaders() == BmpReaderError::Ok && coverBitmap.rewindToData() == BmpReaderError::Ok &&
        coverBitmap.getWidth() > 0 && coverBitmap.getHeight() > 0) {
      const int width = coverBitmap.getWidth();
      const int height = coverBitmap.getHeight();
      const float cropX = width > rect.width ? 1.0f - static_cast<float>(rect.width) / width : 0.0f;
      const float cropY = height > rect.height ? 1.0f - static_cast<float>(rect.height) / height : 0.0f;
      const int x = rect.x + std::max(0, (rect.width - width) / 2);
      const int y = rect.y + std::max(0, (rect.height - height) / 2);
      drawn = renderer.drawBitmap(coverBitmap, x, y, rect.width, rect.height, cropX, cropY);
    }
    coverFile.close();
  }
  if (!drawn) {
    renderer.fillRect(rect.x, rect.y, rect.width, rect.height, false);
    renderer.fillRect(rect.x, rect.y + rect.height / 3, rect.width, rect.height - rect.height / 3, true);
    renderer.drawRect(rect.x, rect.y, rect.width, rect.height, true);
  }
  if (coverCache) {
    const size_t needed = renderer.getRegionByteSize(rect.x, rect.y, rect.width, rect.height);
    if (needed > cached.bytes && needed <= coverCacheCapacity - coverCacheUsed) {
      cached.offset = coverCacheUsed;
      cached.bytes = needed;
      coverCacheUsed += needed;
    }
    if (needed > 0 && needed <= cached.bytes) {
      cached.rect = rect;
      cached.valid = renderer.copyRegionToBuffer(rect.x, rect.y, rect.width, rect.height, &coverCache[cached.offset],
                                                 cached.bytes);
    }
  }
  return true;  // The cover slot is painted, including fallback art.
}

void KeyedCoverCache::begin() {
  if (block) return;
  // Covers on one page do not overlap; two screens' worth covers both pages' cover tiles.
  capacity = 2 * renderer.getRegionByteSize(0, 0, renderer.getScreenWidth(), renderer.getScreenHeight());
  block = makePsramByteBufferNoThrow(capacity);
  if (!block) {
    LOG_DBG("HOME", "No PSRAM for the BookOrbit cover cache (%u bytes); covers draw from the card",
            static_cast<unsigned>(capacity));
    capacity = 0;
  }
  entryCount = 0;
  used = 0;
}

void KeyedCoverCache::release() {
  block.reset();
  capacity = used = entryCount = 0;
}

uint32_t KeyedCoverCache::keyFor(const char* path, const bool variant) {
  uint32_t hash = 2166136261u;
  for (const char* c = path; *c; ++c) hash = (hash ^ static_cast<uint8_t>(*c)) * 16777619u;
  return (hash ^ (variant ? 1u : 0u)) * 16777619u;
}

bool KeyedCoverCache::usable() {
  if (!block) return false;
  const int nowOrientation = static_cast<int>(renderer.getOrientation());
  const bool nowInverted = SETTINGS.screenInverted != 0;
  if (orientation != nowOrientation || inverted != nowInverted) {
    entryCount = 0;
    used = 0;
    orientation = nowOrientation;
    inverted = nowInverted;
  }
  return true;
}

bool KeyedCoverCache::restore(const uint32_t key, const fui::Rect& slot) {
  if (!usable()) return false;
  for (size_t i = 0; i < entryCount; ++i) {
    const Entry& e = entries[i];
    if (e.key == key && e.slot.x == slot.x && e.slot.y == slot.y && e.slot.width == slot.width &&
        e.slot.height == slot.height) {
      const fui::Rect& r = e.region;
      return renderer.copyBufferToRegion(r.x, r.y, r.width, r.height, &block[e.offset], e.bytes);
    }
  }
  return false;
}

void KeyedCoverCache::store(const uint32_t key, const fui::Rect& slot, const fui::Rect& region) {
  if (!usable()) return;
  const fui::Rect& rect = region;
  const size_t needed = renderer.getRegionByteSize(rect.x, rect.y, rect.width, rect.height);
  if (needed == 0) return;
  if (entryCount >= entries.size() || needed > capacity - used) {
    // Full: start over rather than track ages. A Home holds far fewer covers than this.
    entryCount = 0;
    used = 0;
    if (needed > capacity) return;
  }
  Entry& e = entries[entryCount];
  e.key = key;
  e.slot = slot;
  e.region = region;
  e.offset = used;
  e.bytes = needed;
  if (renderer.copyRegionToBuffer(rect.x, rect.y, rect.width, rect.height, &block[e.offset], e.bytes)) {
    used += needed;
    ++entryCount;
  }
}
