#pragma once

#include <cstddef>
#include <string>

#include "MappedInputManager.h"
#include "components/TouchActionButtons.h"

class GfxRenderer;
struct ThemeMetrics;

/**
 * The BookOrbit sync's screens below the title band, drawn from plain values: the activity
 * decides which one shows and with what, these say how it looks. Each layout here serves
 * both the draw and the hit test, so a translated label cannot make the two drift apart.
 *
 * The result screen mirrors KOReaderSyncActivity's: the progress cards and their "Ahead"
 * badge arrived there with CrossInk v1.6.1. The two screens ask the same question with the
 * same two answers; a shared helper would have to live in KOReaderSyncActivity.cpp, which
 * is upstream's, and would conflict on every sync.
 */
namespace BookOrbitSyncScreens {

struct ProgressCard {
  const char* title;
  const char* source;  // Optional, e.g. the remote device name.
  const char* pageText;
  const char* chapter;
  float percentage;  // 0.0 - 1.0
};

// The title band, whose height differs on touch devices: content below it starts from this
// rect, never from metrics.headerHeight.
Rect headerBand(const Rect& screen, const ThemeMetrics& metrics, const MappedInputManager& input);

// The sync's title in the band, with the way back on touch devices: the screens' choices are
// their only other tap targets, and the rest have none at all.
void drawHeader(GfxRenderer& renderer, const Rect& band, bool hasTouchHardware);

// Apply/Upload buttons are pinned above the button hints (or the bottom edge on touch devices) so the
// progress cards can use the space above them.
TouchActionButtons::Layout resultActionLayout(const Rect& screen, const ThemeMetrics& metrics, bool hasTouch);

TouchActionButtons::Layout noRemoteProgressActionLayout(const Rect& screen, const ThemeMetrics& metrics);

// The touch on the two buttons of noRemoteProgressActionLayout, which the update offer shares:
// Tap sets `option` to the button lifted off, Down holds while a finger rests on one.
MappedInputManager::RowTouch promptTouch(const MappedInputManager& input, const Rect& screen,
                                         const ThemeMetrics& metrics, int& option);

// The phase under way: its status message, then either a summary's lines or the phase's
// "done / total" count and bar (0 total = no bar).
void drawStatus(const GfxRenderer& renderer, const Rect& screen, const ThemeMetrics& metrics, int top,
                const char* status, const std::string (&summaryLines)[2], size_t progressDone, size_t progressTotal);

// The choice between the two positions: a card for each, the one further along marked
// "Ahead", and the Apply/Upload buttons with selectedOption highlighted.
void drawResult(const GfxRenderer& renderer, const Rect& screen, const ThemeMetrics& metrics, int top,
                const ProgressCard& remote, const ProgressCard& local, int selectedOption, bool hasTouch);

// The library has a newer copy of the book: says so, with Update / Not now buttons on touch
// devices when the book to download is known (withButtons).
void drawUpdateOffer(const GfxRenderer& renderer, const Rect& screen, const ThemeMetrics& metrics, int top,
                     bool withButtons);

void drawFailure(const GfxRenderer& renderer, const Rect& screen, const ThemeMetrics& metrics, int top,
                 const char* message);

}  // namespace BookOrbitSyncScreens
