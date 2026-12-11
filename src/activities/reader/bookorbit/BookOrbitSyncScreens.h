#pragma once

#include <cstddef>
#include <string>

class GfxRenderer;
struct Rect;
struct ThemeMetrics;

namespace BookOrbitSyncScreens {

// The phase under way: its status message, then either a summary's lines or the phase's
// "done / total" count and bar (0 total = no bar).
void drawStatus(const GfxRenderer& renderer, const Rect& screen, const ThemeMetrics& metrics, int top,
                const char* status, const std::string (&summaryLines)[2], size_t progressDone, size_t progressTotal);

// The library has a newer copy of the book: says so, with Update / Not now buttons on touch
// devices when the book to download is known (withButtons).
void drawUpdateOffer(const GfxRenderer& renderer, const Rect& screen, const ThemeMetrics& metrics, int top,
                     bool withButtons);

void drawFailure(const GfxRenderer& renderer, const Rect& screen, const ThemeMetrics& metrics, int top,
                 const char* message);

}  // namespace BookOrbitSyncScreens
