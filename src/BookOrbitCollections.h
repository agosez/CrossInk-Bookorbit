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
  bool deleteOnRemoval = true;
};
enum class Load { Missing, Ready, Failed };
bool configured();
Load load(Selection& selection);
// Without row indices, the picker still holds just the sources loaded from disk.
bool save(const Sources& sources, bool deleteOnRemoval, const uint16_t* selectedRows, size_t count);
std::unique_ptr<uint16_t[]> options(Sources& available, const Sources& selected);
enum class Action { Checking, Downloading, Updating, Removing };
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
enum class Result { Complete, Failed, Cancelled, Full, Conflict, Protected, Unavailable };
struct Summary {
  unsigned downloaded = 0;
  unsigned removed = 0;
  unsigned deferred = 0;
  Result result = Result::Complete;
  std::string sourceName;
  size_t sourcesChecked = 0;
};
// After the per-book exchange, remember which local data the server has seen.
void acknowledgeMarks(const std::string& path, const std::string& hash, bool highlights, bool bookmarks);
Summary run(Reporter& reporter);
}  // namespace BookOrbitCollections
