#pragma once
#include <Epub.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

#include "BookOrbitBookmarkSync.h"
#include "BookOrbitHighlightSync.h"
#include "BookOrbitSyncClient.h"
#include "BookOrbitSyncReporter.h"
#include "ProgressMapper.h"
#include "util/BookOrbitSmartSync.h"

class GfxRenderer;

/**
 * One book's sync with a BookOrbit server, without a screen of its own: the steps
 * BookOrbitSyncActivity shows and the sleep sync runs unseen.
 *
 * With Wi-Fi up, run() sets the clock, hashes the book and fetches the server's progress on
 * the sync's one TLS session, exchanges the reading stats, highlights and bookmarks over it
 * (BookOrbitStatsUpload, BookOrbitHighlightSync, BookOrbitBookmarkSync), then settles the
 * progress: smart sync decides, or the outcome asks the caller, whose answer applyRemote()
 * or uploadLocal() carries out.
 *
 * The heap and TLS steps mirror KOReaderSyncActivity's; see that file for their rationale.
 */
class BookOrbitSyncEngine {
 public:
  // What the steps show, and the connection they share with what follows the sync.
  class Host : public BookOrbitSyncReporter {
   public:
    // The step under way, drawn in the background.
    virtual void showStatus(const char* message) = 0;
    // The step under way, drawn before a blocking request: false when it could not be.
    virtual bool showStatusNow(const char* message) = 0;
    // The upload's screen, drawn before its request: false when it could not be.
    virtual bool showUploadNow() = 0;
    // What the exchange changed, held long enough to be read. line1 and line2 may be null.
    virtual void showSummary(const char* title, const char* line1, const char* line2) = 0;
    // No request follows on Wi-Fi.
    virtual void releaseNetwork() = 0;

   protected:
    ~Host() = default;
  };

  // The integration harness reads these values from the sleep sync's log
  // (test/integration/harness/sim.py): keep the order.
  enum class Outcome : uint8_t {
    Failed,            // failure() says why
    NoRemoteProgress,  // the server has none for this book: upload, or leave it
    NeedsChoice,       // the positions differ and smart sync cannot settle it (or is off)
    AlreadySynced,
    Applied,  // the server's position, saved for the reader
    Uploaded,
    Postponed,  // unattended: the choice waits for the next manual sync
    Woken,      // a wake press, or Back on the manual sync, ended it between two steps
    // The server's library has no file with this book's hash, so it refused the position:
    // failure() says so. Unlike Failed, no later sync can do better, so what follows the
    // book's sync (the BookOrbit Home's refresh) goes on.
    NotInLibrary,
  };

  // Where the reader left the book.
  struct LocalPosition {
    int spineIndex;
    int pageNumber;
    int totalPagesInSpine;
    // As KOReader-format wire data, computed while the reader still held the Epub.
    KOReaderPosition progress;
  };

  // unattended: the sleep sync, which nobody watches. Smart sync's rules decide even when the
  // setting is off, and what they cannot decide waits for the next manual sync.
  BookOrbitSyncEngine(GfxRenderer& renderer, Host& host, std::string epubPath, LocalPosition local, bool unattended);
  // A book other than the one open (BookOrbitLibrarySync): its position is read from its saved
  // progress once the sync needs it, with the book loaded for the server's position anyway.
  BookOrbitSyncEngine(GfxRenderer& renderer, Host& host, std::string epubPath, bool unattended);

  // Sets the clock, then sync().
  Outcome run();
  // Asks NTP for the time, once per boot: the stats and the uploaded position are dated by it.
  static void setClock();
  // The book's sync, on the session a sync of several books holds when there is one.
  Outcome sync();
  Outcome applyRemote();
  Outcome uploadLocal();
  // Frees the TLS session once no request follows.
  void closeSession() { session.reset(); }

  const std::string& bookPath() const { return epubPath; }
  const LocalPosition& local() const { return localPosition; }
  const std::string& failure() const { return failureMessage; }

  // The choice screen's remote side. The percentage is the remote position recomputed in the
  // local model (see BookOrbitRemotePosition::localPercent): the sender's raw percentage comes
  // from a different engine and orders wrongly here.
  const std::string& remoteDevice() const { return remoteProgress.device; }
  const CrossPointPosition& remotePosition() const { return remotePos; }
  float remotePercent() const { return remoteLocalPercent; }
  // The table of contents' title for the remote chapter, if it has an entry.
  std::optional<std::string> remoteChapterTitle() const;
  bool localIsAhead() const;

  // The server answered the highlight or bookmark exchange with positionIncompatible: its
  // library file changed after this copy was made (a metadata write-back does that), so it
  // takes none of this copy's highlights or bookmarks. A manual sync offers to download the
  // library's copy over this one (BookOrbitCatalogLink::replacePath), which carries the local
  // state across (BookUpdateMigration); a sleep sync leaves the offer to the next manual one.
  bool documentIncompatible() const { return highlights.documentIncompatible() || bookmarks.documentIncompatible(); }
  // The catalog book to download, from the download index or, for a copy that reached the card
  // another way, from the server's match check (which resolves the copy's older hash). 0 when
  // neither knows it: the offer then has no Update.
  int64_t updateBookId() const { return bookToUpdate; }

 private:
  GfxRenderer& renderer;
  Host& host;
  std::string epubPath;
  LocalPosition localPosition;
  // False until ensureLocalPosition() has read a position the caller did not give.
  bool localKnown;
  bool unattended;

  std::shared_ptr<Epub> epub;  // null until lazy-loaded after TLS in fetchProgress()
  std::string documentHash;
  // The sync's one TLS session, created in fetchProgress() and held through every request
  // that follows.
  std::unique_ptr<BookOrbitSyncClient::Session> session;
  BookOrbitHighlightSync highlights{epubPath, documentHash};
  BookOrbitBookmarkSync bookmarks{epubPath, documentHash};

  KOReaderProgress remoteProgress{};
  CrossPointPosition remotePos{};
  float remoteLocalPercent = 0.0f;
  int64_t bookToUpdate = 0;
  std::string failureMessage;
  // The stats, highlights and bookmarks went through, and none is left for a later sync.
  bool exchangesDone = false;

  Outcome failed(std::string message);
  // A final outcome: the book leaves BookOrbitChangeJournal when nothing of it is left to send.
  Outcome settled(Outcome outcome);
  bool decidesAlone() const;
  bool woken() const { return host.wakeRequested(); }
  void ensureEpubLoaded();
  // The saved position, read with the book loaded. False, logged, when it cannot be.
  bool ensureLocalPosition();

  Outcome fetchProgress();
  // The reading stats, then the highlights and bookmarks, on the session fetchProgress()
  // opened. False when a wake press ended the sleep sync on the way.
  bool exchangeReadingData();
  void showExchangeSummaries();
  // statsAccepted: the reading-session events the server accepted this sync.
  void recordSweep(size_t statsAccepted);
  void resolveUpdateBook();
  // Maps the server's position into local pages, then lets smart sync decide or asks.
  Outcome resolveRemoteProgress();
  // Empty when smart sync cannot settle the outcome without asking.
  std::optional<Outcome> decideAutomatically(const BookOrbitSmartSync::Position& local,
                                             const BookOrbitSmartSync::Position& remote);
};
