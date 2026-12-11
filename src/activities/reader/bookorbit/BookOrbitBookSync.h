#pragma once

#include <Epub.h>

#include <memory>
#include <string>

#include "BookOrbitBookmarkSync.h"
#include "BookOrbitHighlightSync.h"
#include "BookOrbitSyncClient.h"
#include "BookOrbitSyncReporter.h"
#include "ProgressMapper.h"
#include "util/BookOrbitSmartSync.h"

class GfxRenderer;
namespace EpubReaderUtils {
struct Progress;
}

// The state of one document on an already connected device. The caller owns
// Wi-Fi, the TLS session, user decisions and navigation.
class BookOrbitBookSync {
 public:
  explicit BookOrbitBookSync(const std::string& path) : epubPath(path) {}
  BookOrbitBookSync(const BookOrbitBookSync&) = delete;
  BookOrbitBookSync& operator=(const BookOrbitBookSync&) = delete;
  enum class Result { Synced, Review, Unmatched, Outdated, Failed, ConnectionFailed, AuthFailed, Cancelled, Conflict };

  static CrossPointPosition localPosition(const EpubReaderUtils::Progress& saved);
  Result syncSavedBook(GfxRenderer& renderer, BookOrbitSyncReporter& reporter,
                       const BookOrbitSyncClient::Session& session, const std::string& matchedHash);

 protected:
  std::string epubPath;
  std::string documentHash;
  std::shared_ptr<Epub> epub;
  BookOrbitHighlightSync highlights{epubPath, documentHash};
  BookOrbitBookmarkSync bookmarks{epubPath, documentHash};

  void ensureEpubLoaded();
  BookOrbitExchangeResult exchangeData(GfxRenderer& renderer, BookOrbitSyncReporter& reporter,
                                       bool drainBookmarks = false);
  bool saveRemote(const CrossPointPosition& position, int64_t timestamp);
  BookOrbitSyncClient::Error uploadLocal(const KOReaderPosition& local, const BookOrbitSmartSync::Position& position);

 private:
  BookOrbitExchangeResult exchangeHighlights(BookOrbitSyncReporter& reporter, bool acceptsSidecar);
  BookOrbitExchangeResult exchangeBookmarks(GfxRenderer& renderer, BookOrbitSyncReporter& reporter, bool acceptsSidecar,
                                            bool drainBookmarks);
  void recordSweep(size_t statsAccepted, bool matched);
  Result syncReadingPosition(GfxRenderer& renderer, BookOrbitSyncReporter& reporter, const KOReaderProgress& remote,
                             const EpubReaderUtils::Progress* saved);
};
