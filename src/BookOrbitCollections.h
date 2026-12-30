#pragma once

#include <BookOrbitHomeShelfSource.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "activities/browser/bookorbit/BookOrbitCatalogDownload.h"

namespace BookOrbitCollections {
using Sources = std::vector<BookOrbitHomeShelfSource>;
struct Selection {
  Sources sources;
  bool deleteOnRemoval = false;
  bool automatic = false;  // part of every BookOrbit sync, the sleep sync's included
};
enum class Load { Missing, Ready, Failed };
bool configured();
Load load(Selection& selection);
// Whether a BookOrbit sync goes on to the collections (Sync Automatically).
bool syncsAutomatically();
// Without row indices, the picker still holds just the sources loaded from disk.
bool save(const Sources& sources, bool deleteOnRemoval, bool automatic, const uint16_t* selectedRows, size_t count);
std::unique_ptr<uint16_t[]> options(Sources& available, const Sources& selected);
enum class Action { Checking, Transferring, Removing };
struct BookPosition {
  size_t current = 0;  // One-based within the selected source, or zero for source-wide work.
  size_t total = 0;
};
class Reporter : public BookOrbitCatalogDownload::Reporter {
 public:
  // A zero source number means the book is being checked against all selections for removal.
  virtual void collectionProgress(const char* source, size_t number, size_t total, Action action, const char* title,
                                  BookPosition book = {}) = 0;
};
// BookFailed: the run went through, but one or more books could not be downloaded.
enum class Result { Complete, Failed, BookFailed, Cancelled, Full, Conflict, Protected, Unavailable };
struct Summary {
  unsigned downloaded = 0;
  unsigned removed = 0;
  unsigned deferred = 0;  // left for the next sync: failed, in conflict, or kept for unsent reading
  unsigned failed = 0;    // those of them that could not be checked or downloaded
  Result result = Result::Complete;
  std::string subject;  // the collection or the first book the result is about, when there is one
  size_t sourcesChecked = 0;
};
// Brings the card in line with the chosen collections: downloads and updates their books, then,
// when Delete on Removal is on and nothing failed, deletes the copies it had downloaded of the
// books that left them. A book that fails is left for the next run.
Summary run(Reporter& reporter);
}  // namespace BookOrbitCollections
