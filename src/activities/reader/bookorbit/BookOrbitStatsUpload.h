#pragma once

#include <cstddef>
#include <string>

class BookOrbitSyncReporter;

namespace BookOrbitStatsUpload {

struct Result {
  size_t accepted;
  bool complete;
};

/**
 * Uploads the reading-session events the reader queued for this book (see
 * BookOrbitStatsQueue) on the sync's open session, one batch per request, and clears the
 * queue once all of it is accepted. Upload-only: BookOrbit has no stats download API, so
 * stats flow CrossInk -> BookOrbit.
 *
 * The accepted count goes in the sweep record even when a later batch fails.
 */
Result uploadQueued(const std::string& epubPath, const std::string& documentHash, BookOrbitSyncReporter& reporter);

}  // namespace BookOrbitStatsUpload
