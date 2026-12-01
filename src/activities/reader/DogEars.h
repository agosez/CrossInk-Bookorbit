#pragma once

#include <cstddef>
#include <cstdint>

// Dog-ears (spec Phase O2): a bookmarked page shows a folded top corner, and the reader menu
// jumps to the next or previous bookmarked page. Bookmarks stay where upstream keeps them
// (BookmarkStore); this is the pure part, shared with the native tests.
namespace DogEars {

// The folded corner's size in pixels: small enough to sit mostly in the page margin.
constexpr int CORNER_SIZE = 20;

// Where a bookmark or the current page sits in the book: its spine item, and its progress
// through that item (page / page count, as BookmarkStore records it).
struct Place {
  uint16_t spineIndex;
  float progress;
};

// The bookmark nearest `current` in the direction asked, or -1 when none lies that way.
// `halfPage` is half a page of the current spine item as progress (0.5 / page count): a
// bookmark closer than that to the current page is that page itself, so it is skipped.
// `places` need not be in order (bookmarks are stored in the order they were made).
inline int adjacent(const Place* places, const size_t count, const Place current, const float halfPage,
                    const bool forward) {
  int best = -1;
  for (size_t i = 0; i < count; ++i) {
    const Place& place = places[i];
    bool ahead;
    bool behind;
    if (place.spineIndex != current.spineIndex) {
      ahead = place.spineIndex > current.spineIndex;
      behind = !ahead;
    } else {
      ahead = place.progress > current.progress + halfPage;
      behind = place.progress < current.progress - halfPage;
    }
    if (forward ? !ahead : !behind) continue;
    if (best < 0) {
      best = static_cast<int>(i);
      continue;
    }
    const Place& chosen = places[best];
    const bool nearer = place.spineIndex != chosen.spineIndex
                            ? (forward ? place.spineIndex < chosen.spineIndex : place.spineIndex > chosen.spineIndex)
                            : (forward ? place.progress < chosen.progress : place.progress > chosen.progress);
    if (nearer) best = static_cast<int>(i);
  }
  return best;
}

}  // namespace DogEars
