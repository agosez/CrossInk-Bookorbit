#pragma once
#include <string>
#include <vector>

#include "BookOrbitAnnotations.h"
#include "BookOrbitBookmarks.h"
#include "BookOrbitStatsQueue.h"
#include "KOReaderSyncClient.h"

/**
 * HTTP client for BookOrbit's KOReader-compatible sync API.
 *
 * BookOrbit exposes the same kosync wire protocol as a plain koreader-sync
 * server (same request/response shapes, same x-auth-user/x-auth-key headers,
 * same userkey = MD5(password)), just mounted under an API prefix instead of
 * the root. We reuse KOReaderProgress since the wire format is identical.
 *
 * Base URL: BookOrbitCredentialStore::getBaseUrl(), e.g.
 *   https://books.example.com/api/v1/koreader
 *
 * API Endpoints:
 *   GET /users/auth - Authenticate (validate credentials)
 *   GET /syncs/progress/:document - Get progress for a document
 *   PUT /syncs/progress - Update progress for a document
 *
 * Authentication:
 *   x-auth-user: username
 *   x-auth-key: MD5 hash of password
 *
 * Document identity: BookOrbit only supports the binary partial-MD5 document
 * hash (see KOReaderDocumentId::calculate), unlike plain koreader-sync servers
 * which can also be configured to match by filename.
 */
class BookOrbitSyncClient {
 public:
  using Error = KOReaderSyncClient::Error;
  // KOReaderSyncClient::Error's enumerators live in KOReaderSyncClient's scope, not in
  // any scope reachable through this type alias. Re-expose them as members of this
  // class so callers can write BookOrbitSyncClient::OK (and this class's own .cpp can
  // use the bare names) instead of reaching back into KOReaderSyncClient everywhere.
  static constexpr Error OK = KOReaderSyncClient::OK;
  static constexpr Error NO_CREDENTIALS = KOReaderSyncClient::NO_CREDENTIALS;
  static constexpr Error NETWORK_ERROR = KOReaderSyncClient::NETWORK_ERROR;
  static constexpr Error AUTH_FAILED = KOReaderSyncClient::AUTH_FAILED;
  static constexpr Error SERVER_ERROR = KOReaderSyncClient::SERVER_ERROR;
  static constexpr Error JSON_ERROR = KOReaderSyncClient::JSON_ERROR;
  static constexpr Error NOT_FOUND = KOReaderSyncClient::NOT_FOUND;
  static constexpr Error INVALID_AUTH_RESPONSE = KOReaderSyncClient::INVALID_AUTH_RESPONSE;
  static constexpr Error LOW_MEMORY = KOReaderSyncClient::LOW_MEMORY;

  /**
   * The identifier this reader reports to BookOrbit as device_id / deviceId.
   *
   * "crossink-" followed by the twelve hex digits of the chip's factory MAC, so two
   * CrossInk readers on the same account are told apart. The server keys everything
   * per device on this id alone — which highlights a device has seen (and therefore
   * which ones it is deemed to have deleted), reading-session ids, device retirement,
   * progress resets; the human-readable device name only appears on progress rows.
   * Two readers sharing one id would silently delete each other's highlights.
   *
   * Stable across reboots and firmware updates; the buffer lives for the program.
   */
  static const char* deviceId();

  /**
   * Keeps one TLS connection open across the requests of a single sync.
   *
   * A sync makes several requests to the same host in a row, and a handshake costs a second
   * or two on this hardware. Hold a Session around the sequence and they share one:
   *
   *   BookOrbitSyncClient::Session session;
   *   getProgress(...);
   *   uploadPageStats(...);
   *
   * Requests made with no Session open behave exactly as before, one connection each. Do
   * not hold one across a user decision — it would keep a socket open while the screen waits.
   */
  class Session {
   public:
    Session();
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
  };

  /**
   * Authenticate with the BookOrbit server (validate credentials).
   * @return OK on success, error code on failure
   */
  static Error authenticate();

  /**
   * Get reading progress for a document.
   * @param documentHash The binary partial-MD5 document hash
   * @param outProgress Output: the progress data
   * @return OK on success, NOT_FOUND if no progress exists, error code on failure
   */
  static Error getProgress(const std::string& documentHash, KOReaderProgress& outProgress);

  /**
   * Update reading progress for a document.
   * @param progress The progress data to upload
   * @return OK on success, error code on failure
   */
  static Error updateProgress(const KOReaderProgress& progress);

  /**
   * Upload queued reading-session events for one document to BookOrbit's
   * page-stats endpoint (POST /plugin/page-stats). Upload-only: the endpoint has no
   * download counterpart, so stats flow CrossInk -> BookOrbit.
   * @param documentHash The binary partial-MD5 document hash
   * @param deviceModel Human-readable device name reported alongside the stats
   * @param events Events to upload (callers batch; keep each call small)
   * @param count Number of events
   * @return OK on success, error code on failure
   */
  static Error uploadPageStats(const std::string& documentHash, const std::string& deviceModel,
                               const BookOrbitStatEvent* events, size_t count);

  /** One file to identify with matchCheck(). */
  struct MatchQuery {
    const char* hash;     // KOReader partial MD5, 32 hex chars
    const char* title;    // label for the server's books to review, or nullptr to send the bare hash
    const char* authors;  // with title; nullptr or "" when unknown
  };
  static constexpr size_t MATCH_CHECK_MAX = 500;  // server-side cap per request
  static constexpr size_t LIBRARY_VERSION_SIZE = 33;

  /**
   * Identify files by content hash (POST /plugin/match-check), the call BookOrbit's
   * KOReader plugin makes to link a device's books to the library. The server resolves a
   * file's current hash, the older hashes it kept when it rewrote a file or delivered a
   * converted copy, then the user's manual links. Every hash it cannot resolve is kept as
   * unmatched; one sent with a title is listed in its "KOReader Books to Review", where it can
   * be linked by hand, while a bare hash stays out of that list. visit() is called once per
   * resolved hash, with the book and the file the hash belongs to. outLibraryVersion (at
   * least LIBRARY_VERSION_SIZE bytes) receives the server's token for its library and links:
   * a different token means an unmatched hash may now resolve.
   */
  static Error matchCheck(const std::string& deviceModel, const MatchQuery* queries, size_t count,
                          void (*visit)(const char* hash, int64_t bookId, int64_t bookFileId, void* context),
                          void* context, char* outLibraryVersion);

  /**
   * Rate a book for this account (PUT /plugin/catalog/books/:bookId/rating, BookOrbit 2.0.1
   * and later), the call BookOrbit's own KOReader plugin makes. Ratings are per user. quarters
   * is the rating in quarter stars, 1 to 20, sent as 0.25 to 5: BookOrbit 3.11 keeps half stars
   * and answers a quarter with HTTP 500, so callers send halves. 0 clears the rating (null). A book whose rating field
   * is locked in its metadata keeps its rating: the server ignores the change and still answers 2xx.
   * @return OK on success, NOT_FOUND when the server has no such book, error code on failure
   */
  static Error setRating(int64_t bookId, uint8_t quarters);

  static constexpr size_t BOOK_STATES_MAX = 200;  // server-side cap per request

  /**
   * This account's ratings of the books with these content hashes (POST /plugin/book-states,
   * the call BookOrbit's KOReader plugin makes to sync read status and ratings both ways).
   * Only hashes are sent, so the server changes nothing. visit() is called once per hash the
   * server knows, with its rating in whole stars (the server rounds 4.5 up to 5): 1 to 5, or 0
   * when the book has none. The exact rating is in the book's details.
   */
  static Error fetchRatings(const std::string& deviceModel, const char* const* hashes, size_t count,
                            void (*visit)(const char* hash, uint8_t stars, void* context), void* context);

  /**
   * Record a completed sync on the server (POST /plugin/sweeps), the same call BookOrbit's
   * own KOReader plugin makes at the end of a sweep.
   *
   * The sweep is this device's declaration that it uploads its own page timings. A device
   * with no sweep in the server's recent-sweep window is treated as a plain KOReader
   * install, and the server fabricates estimated reading sessions from every advancing
   * progress push — duplicating the measured sessions uploadPageStats already carried.
   * Recording the sweep suppresses that estimation and makes the server retire estimates
   * that measured sessions overlap.
   *
   * The counters are informational telemetry mirroring the plugin's report of what the
   * sync did; the sweep row itself is what matters.
   *
   * @param deviceModel Human-readable device name reported alongside the sweep
   * @param booksMatched Books the server recognised this sync (0 or 1: a sync covers one book)
   * @param pageStatsUploaded Reading-session events the server accepted this sync
   * @param annotationsUpserted Highlights sent to the server this sync
   * @return OK on success, error code on failure
   */
  static Error completeSweep(const std::string& deviceModel, uint32_t booksMatched, uint32_t pageStatsUploaded,
                             uint32_t annotationsUpserted);

  /**
   * Whether the server takes `sidecarState` on the highlight and bookmark exchanges: the
   * "sidecarState" capability of GET /plugin/version, BookOrbit 3.5.0 and later.
   *
   * Asked once per boot, and only a definite answer is kept: the capability list, or a 404 from
   * a server with no such route. A transport failure or a server error answers false for this
   * sync and asks again on the next one. Leaving the field out is always safe; sending it to a
   * server that does not know it fails the whole exchange with HTTP 400.
   */
  static bool acceptsSidecarState();

  /**
   * Send one batch of local highlight changes to BookOrbit's annotation exchange
   * (POST /plugin/annotations/exchange).
   *
   * Two-way: local changes go up, and whatever the server wants applied locally comes back in
   * outIncoming. Pass nullptr to ignore that half -- the server keeps every change it offered
   * pending until ackAnnotations names it, so nothing is lost by not reading it.
   *
   * Send `keys` on the first request of a sync only, and empty on the ones that follow --
   * the server reads it as the device's complete set and deletes what is missing from it.
   * Keep batches at BOOKORBIT_ANNOTATION_BATCH; the payload has to fit beside an open TLS
   * session.
   *
   * Since BookOrbit 3.5.0 the server keeps this state per device and book file, not per device:
   * the first exchange after a server upgrade offers back every highlight of the book, this
   * device's own included, as if it were a new device.
   *
   * @param documentHash The binary partial-MD5 document hash
   * @param deviceModel Human-readable device name reported alongside the annotations
   * @param keys The device's full key set, or count=0/complete=false to suppress deletions; its
   *             sidecar state goes out only when stated (see acceptsSidecarState)
   * @param changes Annotations to send (may be empty when only `keys` needs to go out)
   * @param changeCount Number of annotations
   * @param outUnmatched Set when the server does not recognise this document at all
   * @param outIncoming Receives the server's own changes, capped at BOOKORBIT_ANNOTATION_BATCH;
   *                    entries already present (same serverId) are not appended twice, so the
   *                    same vector can accumulate across pull rounds
   * @param outMorePending Set when the server holds more changes than this response carried,
   *                       or converted positions this round that ship on the next request
   * @param skipServerIds Changes neither collected nor counted: the ones this sync already
   *                      failed to apply, which the server offers again until acknowledged
   * @param outOffered Receives how many changes the response offered, skipped ones aside,
   *                   whether they fit in outIncoming or not
   * @param outDeviceDeleted Receives how many highlights the server deleted because `keys` no
   *                         longer named them (0 from a server that does not say)
   * @return OK on success, error code on failure
   */
  static Error exchangeAnnotations(const std::string& documentHash, const std::string& deviceModel,
                                   const BookOrbitAnnotationKeys& keys, const BookOrbitAnnotation* changes,
                                   size_t changeCount, bool& outUnmatched,
                                   std::vector<BookOrbitIncomingAnnotation>* outIncoming = nullptr,
                                   bool* outMorePending = nullptr, const std::vector<uint32_t>* skipServerIds = nullptr,
                                   size_t* outOffered = nullptr, uint32_t* outDeviceDeleted = nullptr);

  /**
   * Acknowledge server-side annotation changes that landed on the device
   * (POST /plugin/annotations/exchange-ack).
   *
   * The server keeps every change it offered pending until this call names it, which is what
   * stops a highlight created on the web from being lost when applying it fails halfway. Only
   * acknowledge what actually landed: an entry left out simply comes back next sync.
   *
   * @param applied Entries that landed locally, with the serverId and version the server sent
   * @return OK on success, error code on failure
   */
  static Error ackAnnotations(const std::string& documentHash, const std::string& deviceModel,
                              const std::vector<BookOrbitAckEntry>& applied,
                              const std::vector<BookOrbitAckEntry>& deleted);

  /**
   * Two-way bookmark exchange (POST /plugin/bookmarks/exchange). Same envelope and key
   * semantics as exchangeAnnotations; entries are position-only. Never skipped when there is
   * nothing to send -- this request is what brings the server's bookmark changes down.
   */
  static Error exchangeBookmarks(const std::string& documentHash, const std::string& deviceModel,
                                 const BookOrbitAnnotationKeys& keys, const BookOrbitBookmark* changes,
                                 size_t changeCount, bool& outUnmatched,
                                 std::vector<BookOrbitIncomingBookmark>* outIncoming = nullptr,
                                 bool* outMorePending = nullptr);

  /**
   * Acknowledge applied bookmark changes (POST /plugin/bookmarks/exchange-ack). An applied
   * add carries the LOCAL identity this device minted for it ({key, datetime, pos}) -- the
   * server has nothing else to link its copy to. Deletions acknowledge by serverId alone.
   */
  static Error ackBookmarks(const std::string& documentHash, const std::string& deviceModel,
                            const std::vector<BookOrbitBookmarkAck>& applied,
                            const std::vector<uint32_t>& deletedServerIds);

  /**
   * Get human-readable error message for the last error.
   */
  static std::string errorString(Error error);

  /** HTTP status code from the last request (for diagnostics). */
  static int lastHttpCode;

  /** Transport-layer error from the last request (for diagnostics). */
  static int lastTransportError;

  /**
   * Set by the last highlight or bookmark exchange when the server listed this document under
   * `positionIncompatible` (BookOrbit 3.6.0 and later): it knows the book only by an older hash
   * of its file, so this copy's positions cannot be placed and nothing is exchanged. The
   * exchange reports the book as unmatched, which records nothing as sent; this says why.
   */
  static bool lastPositionIncompatible;
};
