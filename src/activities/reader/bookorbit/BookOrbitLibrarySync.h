#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "BookOrbitSyncEngine.h"

class GfxRenderer;

/**
 * The other books' share of a BookOrbit sync when Books to Sync is All Books. After the open
 * book, every book with something to send or to receive goes through BookOrbitSyncEngine in
 * its unattended mode, all on one TLS session. Smart sync's rules settle each position, and a
 * position they cannot settle waits until the book is synced from the book itself.
 *
 * The card is never walked. A book is synced when it changed on this device since its last
 * sync (BookOrbitChangeJournal, or a Recent Book whose saved position moved away from its sync
 * marker or whose reading stats wait in its queue), or on the server: a Recent Book the
 * catalog says was read since that marker's date, or one with highlights waiting for this
 * device. Of the books in progress on the server (the catalog's Continue Reading), the
 * catalog downloads on the card are synced the same way once read there since their last
 * sync; one never opened here gets its position kept for its first opening
 * (BookOrbitKeptPosition), as opening it now would mean building its cache.
 */
class BookOrbitLibrarySync final : private BookOrbitSyncEngine::Host {
 public:
  // The rest wait for the next sync, still listed.
  static constexpr size_t MAX_BOOKS_PER_SYNC = 20;

  struct Summary {
    size_t synced = 0;     // settled, or nothing was left to settle
    size_t postponed = 0;  // the position waits for a choice, made from the book
    size_t failed = 0;
  };

  // The manual sync's screen: called before each book, then with done == total.
  struct Progress {
    void* context = nullptr;
    void (*onBook)(void* context, size_t done, size_t total) = nullptr;
  };

  // wake: the sleep sync's wake press, null when somebody watches. progress: none for the sleep sync.
  BookOrbitLibrarySync(GfxRenderer& renderer, bool (*wake)(), Progress progress);

  // Before Wi-Fi, which takes its share of the heap: lists the books changed on this device
  // and hashes the Recent Books the server is asked about. skipPath: the open book, synced on
  // its own first.
  void prepare(const std::string& skipPath);
  // With Wi-Fi up and the clock set (BookOrbitSyncEngine::setClock()), no session open: asks
  // the server which Recent Books changed there and which books are in progress there, then
  // syncs each book listed. False when a wake press ended it.
  bool run();
  const Summary& summary() const { return totals; }

 private:
  // Held through the TLS session: the hash inline, the path the one allocation.
  struct Book {
    std::string path;
    char hash[33] = {};    // empty for a book outside Recent Books: the engine hashes it
    int64_t bookId = 0;    // its catalog id, 0 when it is no catalog download
    int64_t syncedAt = 0;  // the sync marker's date, 0 without one
    bool changedHere = false;
    bool changedThere = false;
    bool keep = false;  // never opened here: its position is kept, not synced
  };

  GfxRenderer& renderer;
  bool (*wake)();
  Progress progress;
  std::string skipped;  // the open book
  std::vector<Book> books;
  Summary totals;

  // The server's half of the list, asked before the session: the catalog listing has a
  // connection of its own.
  void askCatalog();
  void askRecentlyRead();
  void askPendingHighlights();
  BookOrbitSyncEngine::Outcome keepPosition(const Book& book);
  void report(size_t done, size_t total) const;

  // BookOrbitSyncEngine::Host. Nothing of a single book is drawn; the session and Wi-Fi
  // belong to the caller.
  void beginPhase(const char*, size_t) override {}
  void reportProgress(size_t, size_t) override {}
  void endPhase() override {}
  bool wakeRequested() const override { return wake != nullptr && wake(); }
  void showStatus(const char*) override {}
  bool showStatusNow(const char*) override { return true; }
  bool showUploadNow() override { return true; }
  void showSummary(const char*, const char*, const char*) override {}
  void releaseNetwork() override {}
};
