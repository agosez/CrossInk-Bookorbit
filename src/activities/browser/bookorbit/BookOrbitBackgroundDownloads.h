#pragma once

#include "AppCapabilities.h"

#if CROSSINK_APP_BACKGROUND_DOWNLOADS

#include <cstddef>
#include <cstdint>

class GfxRenderer;
class MappedInputManager;

/**
 * Catalog downloads that run while the catalog stays usable (and a BookOrbit Home shelf's,
 * with Wi-Fi at Home up): one task works through a queue of up to MAX_QUEUED books, each
 * fetched, placed and indexed the way the catalog's download screen did
 * (BookOrbitCatalogDownload). Rows read a book's progress with status(). PSRAM boards only:
 * the transfer's TLS session runs beside the catalog's own.
 *
 * Leaving the catalog or opening a book with downloads still queued goes through finish(),
 * which waits for them behind a "Finishing downloads..." popup; Back cancels them.
 */
namespace BookOrbitBackgroundDownloads {

constexpr int MAX_QUEUED = 8;

enum class State : uint8_t { None, Queued, Active, Done, Failed };

enum class Enqueued : uint8_t { Added, AlreadyQueued, QueueFull, NoTask };

// Queues the catalog book. title is shown nowhere but the log.
Enqueued enqueue(int64_t bookId, const char* title);

struct Status {
  State state = State::None;
  size_t done = 0;
  size_t total = 0;
  bool cardFull = false;  // Failed: the card had no room
};

// The book's place in the queue, or State::None. Done keeps its path in outPath (when not
// null, at least outSize bytes) until the next enqueue() reuses the slot.
Status status(int64_t bookId, char* outPath = nullptr, size_t outSize = 0);

// Books queued or under way.
int pending();

// Changes each time a book starts, moves on a few percent, or ends: a screen showing the
// queue redraws when it differs from the value it last drew.
uint32_t changeCount();

// Cancels the queue: the book under way stops (its staged bytes are dropped), the rest
// never start.
void cancelAll();

// With downloads pending: a "Finishing downloads..." popup until none is left, or Back
// cancels them. Returns at once when nothing is pending. Draws under a RenderLock.
void finish(GfxRenderer& renderer, MappedInputManager& input);

}  // namespace BookOrbitBackgroundDownloads

#endif
