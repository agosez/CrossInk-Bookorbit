#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "BookOrbitBookmarks.h"

class BookOrbitSyncReporter;
class Epub;
class GfxRenderer;

/**
 * One book's bookmarks exchange with BookOrbit, on the sync's one open session.
 *
 * The same phases as the highlights (see BookOrbitHighlightSync), with the identity
 * convention inverted (see BookOrbitBookmarks.h): applying a web bookmark MINTS a local
 * identity and reports it in the acknowledgment.
 *
 * epubPath and documentHash are the owning activity's, read at each step.
 */
class BookOrbitBookmarkSync {
 public:
  BookOrbitBookmarkSync(const std::string& epubPath, const std::string& documentHash)
      : epubPath(epubPath), documentHash(documentHash) {}

  // Copies the first batch to upload and builds the key set, before the exchange.
  void prepare(bool serverAcceptsSidecar);
  // Uploads the first batch with the key set and brings the server's first changes down.
  void exchange();
  // Uploads the rest of the backlog, one batch per request on the session already open, in the
  // order the bookmarks were made. Each accepted batch moves the watermark, so a failure or a
  // wake leaves the rest to the next sync. Runs before drainIncoming(): the identities that
  // minting received bookmarks adds would otherwise sit among the ones still to send.
  void sendBacklog(BookOrbitSyncReporter& reporter);

  bool hasIncoming() const { return !incomingBookmarks.empty(); }
  // The exchange went through, and neither side has bookmark changes left for a later sync.
  bool finished() const { return exchanged && !moreToSend && incomingBookmarks.empty() && !incomingMore; }
  // Applies the changes in hand, then pulls and applies the rest one batch per request, until
  // the server offers nothing more this device can take. Streams each received bookmark's
  // chapter to place it, in the lent framebuffer (see placeReceivedBookmark): no RenderLock may
  // be held by the caller.
  void drainIncoming(const std::shared_ptr<Epub>& epub, GfxRenderer& renderer, BookOrbitSyncReporter& reporter);

  // The exchange went through and no bookmark waits to go up.
  bool localChangesSent() const { return exchanged && !moreToSend; }
  uint16_t sent() const { return bookmarksSent; }
  uint16_t added() const { return bookmarksAdded; }
  uint16_t removed() const { return bookmarksRemoved; }
  bool changedAnything() const { return bookmarksSent > 0 || bookmarksAdded > 0 || bookmarksRemoved > 0; }
  // See BookOrbitHighlightSync::documentIncompatible().
  bool documentIncompatible() const { return incompatibleDocument; }

 private:
  // Reads the store and the bookmarks again for the batch after `watermark`: neither stays
  // resident beside the session. False when either cannot be read.
  bool prepareNextBatch(uint32_t watermark, bool& outMore);
  // Applies the batch in hand and acknowledges it. Returns how many changes left the server's
  // offer: 0 when the acknowledgment failed or nothing could be applied.
  size_t applyIncomingBatch(const std::shared_ptr<Epub>& epub, GfxRenderer& renderer);

  const std::string& epubPath;
  const std::string& documentHash;

  std::vector<BookOrbitBookmark> pendingBookmarks;
  uint32_t pendingBookmarkWatermark = 0;
  // The watermark the first batch started from, and whether more follow it.
  uint32_t bookmarkWatermark = 0;
  bool moreToSend = false;
  // Bookmarks above the watermark when the sync began, for the progress bar.
  uint16_t bookmarksToSend = 0;
  // The first request was accepted for this document: the backlog and the pulls may follow.
  bool exchanged = false;
  std::vector<BookOrbitAnnotationKey> pendingBookmarkKeys;
  bool pendingBookmarkKeysComplete = false;
  BookOrbitSidecarState pendingBookmarkSidecar = BookOrbitSidecarState::Unstated;
  bool bookmarkStoreUnmarked = false;
  // See BookOrbitBookmarkStore::isFirstVersion(). The store moves on after this exchange; when it
  // has been through one before, this exchange first asks the server for every bookmark again.
  bool firstVersionStore = false;
  bool recoveringReceived = false;
  std::vector<BookOrbitIncomingBookmark> incomingBookmarks;
  // What the last reply held in all, and whether the server keeps more back.
  size_t incomingOffered = 0;
  bool incomingMore = false;
  uint16_t bookmarksSent = 0;
  uint16_t bookmarksAdded = 0;
  uint16_t bookmarksRemoved = 0;
  bool incompatibleDocument = false;
  // Their exchange still builds its key set as JSON nodes, and above this the set and its
  // JSON stop fitting beside a TLS session, so it is not sent and the server is told the set
  // is incomplete instead of being left to infer deletions. The highlight key set is written
  // straight into its request body and bounded by the heap instead.
  static constexpr size_t MAX_KEYS_PER_SYNC = 64;
  // A book holds at most 1024 bookmarks; the bound only stops a server that keeps offering
  // what this device acknowledged.
  static constexpr size_t MAX_INCOMING_ROUNDS = 1024 / BOOKORBIT_BOOKMARK_BATCH + 1;
};
