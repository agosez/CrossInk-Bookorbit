#include "HomeActivity.h"

#include <Bitmap.h>
#include <Epub.h>
#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <HalDisplay.h>
#include <HalStorage.h>
#include <I18n.h>
#include <ImageToneProfile.h>
#include <LibraryScanPolicy.h>
#include <Memory.h>
#include <MemoryBudget.h>
#include <Serialization.h>
#include <Utf8.h>
#include <Xtc.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "../reader/BookReadingStats.h"
#include "../reader/BookStatsActivity.h"
#include "../reader/BookStatsTracking.h"
#include "../reader/EpubReaderUtils.h"
#include "BookActions.h"
#include "BookOrbitCredentialStore.h"
#include "BookOrbitDownloadIndex.h"
#include "BookOrbitHomeStore.h"
#include "BookmarkStore.h"
#include "ClippingStore.h"
#include "CrossPointSettings.h"
#include "CrossPointState.h"
#include "FilenameFontSystem.h"
#include "GlobalActions.h"
#include "MappedInputManager.h"
#include "RecentBookProgress.h"
#include "RecentBooksStore.h"
#include "SavedItemsHomeActivity.h"
#include "SilentRestart.h"
#include "activities/browser/bookorbit/BookOrbitCatalogLink.h"
#include "activities/util/ConfirmationActivity.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/UITheme.h"
#include "components/themes/bookorbit/BookOrbitHomeText.h"
#include "components/themes/dashboard/DashboardTheme.h"
#include "components/themes/lyra/LyraCarouselTheme.h"
#include "components/themes/minimal/MinimalTheme.h"
#include "fontIds.h"
#include "network/BookOrbitHomePagesApi.h"
#include "util/RecentBookData.h"

namespace {
constexpr uint32_t CAROUSEL_CACHE_MAGIC = 0x43434152;  // "CCAR"
// Cached frames contain only carousel artwork. Bump this whenever its
// rendering changes so stale snapshots are rebuilt after OTA.
constexpr uint16_t CAROUSEL_CACHE_VERSION = 7;
constexpr char LEGACY_CAROUSEL_CACHE_PATH[] = "/.crosspoint/home_carousel_cache.bin";
constexpr char CAROUSEL_CACHE_TMP_PATH[] = "/.crosspoint/home_carousel_cache.tmp";
constexpr uint32_t CAROUSEL_FRAME_MIN_FREE_AFTER_ALLOC = 64U * 1024U;
constexpr uint32_t CAROUSEL_FRAME_MIN_MAX_ALLOC_AFTER_ALLOC = 24U * 1024U;
constexpr unsigned long HOME_BOOK_SWAP_LONG_PRESS_MS = 1000;
constexpr int HOME_BOOK_SWAP_RECENT_COUNT = 2;

enum class HomeMenuAction {
  BrowseFiles,
  ContinueReading,
  Library,
  BookOrbitCatalog,
  Plugins,
  ReadingStats,
  Bookmarks,
  FileTransfer,
  Settings,
  CustomizeHome,  // the BookOrbit Home's pages
};

struct HomeMenuEntry {
  const char* label;
  UIIcon icon;
  HomeMenuAction action;
};

struct HomeMenuEntries {
  // Room for every entry the fullest menu can hold, with headroom. That menu is the
  // selectable one: Continue Reading, Browse Files, Recent Books, OPDS, BookOrbit, Reading
  // Stats, Bookmarks/Clippings, File Transfer and Settings — nine. It was exactly eight
  // before BookOrbit was added, so the ninth was dropped, and since Settings is pushed last
  // it was Settings that vanished from the home menu. Overflow is logged rather than silent
  // so the next entry added here cannot repeat that.
  static constexpr int kCapacity = 12;
  std::array<HomeMenuEntry, kCapacity> entries{};
  int count = 0;

  void push(const HomeMenuEntry& entry) {
    if (count >= kCapacity) {
      LOG_ERR("HOME", "Home menu is full (%d); dropping entry '%s'", kCapacity, entry.label ? entry.label : "");
      return;
    }
    entries[count++] = entry;
  }

  int size() const { return count; }

  const HomeMenuEntry& operator[](int index) const { return entries[index]; }
};

bool containsPoint(const Rect& rect, const int x, const int y) {
  return x >= rect.x && x < rect.x + rect.width && y >= rect.y && y < rect.y + rect.height;
}

struct CarouselCacheHeader {
  uint32_t magic;
  uint16_t version;
  uint16_t frameCount;
  uint32_t frameBufferSize;
  uint64_t keyHash;
  uint16_t screenWidth;
  uint16_t screenHeight;
  uint16_t centerCoverW;
  uint16_t centerCoverH;
  uint16_t sideCoverW;
  uint16_t sideCoverH;
};

uint64_t fnvHash64(const std::string& s) {
  uint64_t hash = 14695981039346656037ull;
  for (char c : s) {
    hash ^= static_cast<uint8_t>(c);
    hash *= 1099511628211ull;
  }
  return hash;
}

bool hasAnyBookStats(const BookReadingStats& stats) {
  return stats.sessionCount > 0 || stats.totalReadingSeconds > 0 || stats.totalPagesTurned > 0 || stats.isCompleted ||
         stats.startDate.isValid() || stats.finishedDate.isValid();
}

bool hasAnyGlobalStats(const GlobalReadingStats& stats) {
  return stats.totalSessions > 0 || stats.totalReadingSeconds > 0 || stats.totalPagesTurned > 0 ||
         stats.completedBooks > 0 || stats.displayLongestReadingStreak() > 0;
}

bool hasHeapForCarouselFrameCache() {
  return ESP.getFreeHeap() >= CAROUSEL_FRAME_MIN_FREE_AFTER_ALLOC &&
         ESP.getMaxAllocHeap() >= CAROUSEL_FRAME_MIN_MAX_ALLOC_AFTER_ALLOC;
}

void updateRecentBookCover(const RecentBook& book) {
  if (!RECENT_BOOKS.updateBook(book.path, book.title, book.author, book.coverBmpPath, book.coverState)) {
    LOG_ERR("HOME", "failed to update recent book metadata: %s", book.path.c_str());
  }
}

void markCoverMissing(RecentBook& book) {
  book.coverBmpPath.clear();
  book.coverState = RecentBook::CoverState::Missing;
  updateRecentBookCover(book);
}

bool hasThumbnailPlaceholder(const std::string& coverBmpPath) {
  return coverBmpPath.find("[WIDTH]") != std::string::npos || coverBmpPath.find("[HEIGHT]") != std::string::npos;
}

std::string getReusableCoverPath(const RecentBook& book) {
  if (FsHelpers::hasEpubExtension(book.path)) {
    return Epub(book.path, "/.crosspoint").getThumbBmpPath();
  }
  if (FsHelpers::hasXtcExtension(book.path)) {
    return Xtc(book.path, "/.crosspoint").getThumbBmpPath();
  }
  return book.coverBmpPath;
}

bool ensureReusableCoverPath(RecentBook& book) {
  if (book.coverState == RecentBook::CoverState::Missing || hasThumbnailPlaceholder(book.coverBmpPath)) {
    return false;
  }

  const std::string reusablePath = getReusableCoverPath(book);
  if (reusablePath.empty() || reusablePath == book.coverBmpPath) {
    return false;
  }

  book.coverBmpPath = reusablePath;
  updateRecentBookCover(book);
  return true;
}

const char* savedItemsLabel(bool hasBookmarks, bool hasClippings) {
  if (hasBookmarks && hasClippings) return tr(STR_BOOKMARKS_AND_CLIPPINGS);
  if (hasClippings) return tr(STR_CLIPPINGS);
  return tr(STR_BOOKMARKS);
}

void appendHomeMenuItems(HomeMenuEntries& items, bool hasPlugins, bool hasReadingStats, bool hasBookmarks,
                         bool hasClippings) {
  items.push({tr(STR_BROWSE_FILES), Folder, HomeMenuAction::BrowseFiles});
  items.push({tr(STR_LIBRARY), Library, HomeMenuAction::Library});

  if (hasPlugins) {
    items.push({tr(STR_PLUGINS), UIIcon::Plugins, HomeMenuAction::Plugins});
  }
  if (BOOKORBIT_STORE.hasCredentials()) {
    items.push({tr(STR_BOOKORBIT), Library, HomeMenuAction::BookOrbitCatalog});
  }
  if (hasReadingStats) {
    items.push({tr(STR_READING_STATS), Chart, HomeMenuAction::ReadingStats});
  }
  if (hasBookmarks || hasClippings) {
    items.push({savedItemsLabel(hasBookmarks, hasClippings), BookmarkIcon, HomeMenuAction::Bookmarks});
  }

  items.push({tr(STR_FILE_TRANSFER), Transfer, HomeMenuAction::FileTransfer});
  items.push({tr(STR_SETTINGS_TITLE), Settings, HomeMenuAction::Settings});
}

HomeMenuEntries buildHomeMenuItems(bool hasPlugins, bool hasReadingStats, bool hasBookmarks, bool hasClippings) {
  HomeMenuEntries items;
  appendHomeMenuItems(items, hasPlugins, hasReadingStats, hasBookmarks, hasClippings);
  return items;
}

HomeMenuEntries buildMinimalMenuItems(bool hasPlugins, bool hasReadingStats, bool hasBookmarks, bool hasClippings) {
  HomeMenuEntries items;
  // The BookOrbit theme has no Browse or Settings hint to reach the rest, so its menu holds them too.
  const bool fullMenu = UITheme::hasBookOrbitHome();
  if (SETTINGS.isLibraryFileBrowserSwapped()) {
    items.push({tr(STR_BROWSE_FILES), Folder, HomeMenuAction::BrowseFiles});
  } else {
    items.push({tr(STR_LIBRARY), Library, HomeMenuAction::Library});
    if (fullMenu) items.push({tr(STR_BROWSE_FILES), Folder, HomeMenuAction::BrowseFiles});
  }

  if (hasPlugins) {
    items.push({tr(STR_PLUGINS), UIIcon::Plugins, HomeMenuAction::Plugins});
  }
  if (BOOKORBIT_STORE.hasCredentials()) {
    // Its own icon: the menu's tiles show icons, and Library already has this one.
    items.push({tr(STR_BOOKORBIT), UIIcon::BookOrbit, HomeMenuAction::BookOrbitCatalog});
  }
  if (hasBookmarks || hasClippings) {
    items.push({savedItemsLabel(hasBookmarks, hasClippings), BookmarkIcon, HomeMenuAction::Bookmarks});
  }
  if (hasReadingStats) {
    items.push({tr(STR_READING_STATS), Chart, HomeMenuAction::ReadingStats});
  }

  items.push({tr(STR_FILE_TRANSFER), Transfer, HomeMenuAction::FileTransfer});
  if (fullMenu) {
    items.push({tr(STR_HOME_CUSTOMIZE), UIIcon::HomeLayout, HomeMenuAction::CustomizeHome});
    items.push({tr(STR_SETTINGS_TITLE), Settings, HomeMenuAction::Settings});
  }
  return items;
}

HomeMenuEntries buildSelectableHomeMenuItems(bool hasPlugins, bool hasReadingStats, bool hasBookmarks,
                                             bool hasClippings, bool includeContinueReading) {
  HomeMenuEntries items;
  if (includeContinueReading) {
    items.push({tr(STR_CONTINUE_READING), Book, HomeMenuAction::ContinueReading});
  }
  appendHomeMenuItems(items, hasPlugins, hasReadingStats, hasBookmarks, hasClippings);
  return items;
}

HomeMenuAction homeActionForInitialMenuItem(HomeMenuItem item) {
  switch (item) {
    case HomeMenuItem::FILE_BROWSER:
      return HomeMenuAction::BrowseFiles;
    case HomeMenuItem::LIBRARY:
      return HomeMenuAction::Library;
    case HomeMenuItem::BOOKORBIT_BROWSER:
      return HomeMenuAction::BookOrbitCatalog;
    case HomeMenuItem::PLUGINS:
      return HomeMenuAction::Plugins;
    case HomeMenuItem::FILE_TRANSFER:
      return HomeMenuAction::FileTransfer;
    case HomeMenuItem::SETTINGS_MENU:
      return HomeMenuAction::Settings;
    case HomeMenuItem::NONE:
    default:
      return HomeMenuAction::ContinueReading;
  }
}

int findMenuActionIndex(const HomeMenuEntries& items, HomeMenuAction action) {
  for (int i = 0; i < items.size(); ++i) {
    if (items[i].action == action) {
      return i;
    }
  }
  return -1;
}

// The Minimal and BookOrbit menu reopens on the entry last opened from it, in RAM only: a
// restart, such as the C3's into the BookOrbit catalog, starts it over on the first entry.
// That menu never holds Continue Reading, which stands for "none yet".
HomeMenuAction lastMinimalMenuAction = HomeMenuAction::ContinueReading;

// The BookOrbit theme draws its own Home; should that UI fail to allocate, it is Minimal.
bool isMinimalTheme() {
  return static_cast<CrossPointSettings::UI_THEME>(SETTINGS.uiTheme) == CrossPointSettings::UI_THEME::MINIMAL ||
         UITheme::hasBookOrbitHome();
}

bool isDashboardTheme() {
  return static_cast<CrossPointSettings::UI_THEME>(SETTINGS.uiTheme) == CrossPointSettings::UI_THEME::DASHBOARD;
}

bool usesMinimalHomeInteraction() { return isMinimalTheme() || isDashboardTheme(); }

bool showMinimalHomeButtonHints(const MappedInputManager& mappedInput) { return !mappedInput.hasTouch(); }

bool isAnyFrontButtonPressed(const MappedInputManager& mappedInput) {
  return mappedInput.isFrontButtonPressed(HalGPIO::BTN_BACK) ||
         mappedInput.isFrontButtonPressed(HalGPIO::BTN_CONFIRM) ||
         mappedInput.isFrontButtonPressed(HalGPIO::BTN_LEFT) || mappedInput.isFrontButtonPressed(HalGPIO::BTN_RIGHT);
}

int minimalHomeNavCount(const bool hasCurrentBook) { return hasCurrentBook ? 4 : 3; }

std::string exactHomeCoverPath(const RecentBook& book, const Rect& coverRect) {
  if (book.coverBmpPath.empty()) {
    return {};
  }
  if (FsHelpers::hasEpubExtension(book.path)) {
    return Epub(book.path, "/.crosspoint").getAdaptiveThumbBmpPath(coverRect.width, coverRect.height);
  }
  return UITheme::getCoverThumbPath(book.coverBmpPath, coverRect.width, coverRect.height, false);
}

void appendCarouselCoverStateToKey(std::string& key, const RecentBook& book) {
  key += book.path;
  key += '\0';
  key += book.title;
  key += '\0';
  key += book.coverBmpPath;
  key += '\0';

  if (book.coverBmpPath.empty()) {
    key += "0:0";
    key += '\0';
    return;
  }

  const std::string centerPath =
      UITheme::getCoverThumbPath(book.coverBmpPath, LyraCarouselTheme::kCenterThumbW, LyraCarouselTheme::kCenterThumbH);
  const std::string sidePath =
      UITheme::getCoverThumbPath(book.coverBmpPath, LyraCarouselTheme::kSideCoverW, LyraCarouselTheme::kSideCoverH);
  key += Storage.exists(centerPath.c_str()) ? '1' : '0';
  key += ':';
  key += Storage.exists(sidePath.c_str()) ? '1' : '0';
  key += '\0';
}

void buildCarouselCacheKey(const std::vector<RecentBook>& recentBooks, const GfxRenderer& renderer, std::string& key,
                           uint64_t& keyHash) {
  key.clear();
  key.reserve(512);
  key += SETTINGS.filenameFallbackFont;
  key += '\0';
  key += std::to_string(filenameFontSystem.fingerprint());
  key += '\0';
  // Artwork includes Dark Mode's image-polarity correction. Progress, stats,
  // headers and menus are drawn live, so reading cannot invalidate this cache.
  key += SETTINGS.screenInverted ? "dark:1" : "dark:0";
  key += "safe-home:1";
  for (const auto edge : renderer.getViewableInsets().edges) key += static_cast<char>(edge);
  // Artwork positions follow the global header's reserved space.
  if (SETTINGS.displayStatusBarTextSize != 0) {
    key += "status-size:";
    key += static_cast<char>('0' + SETTINGS.displayStatusBarTextSize);
  }
  key += '\0';
  for (const auto& book : recentBooks) {
    appendCarouselCoverStateToKey(key, book);
  }
  keyHash = fnvHash64(key);
}

std::string carouselCachePath(int bookIdx) {
  char path[64];
  snprintf(path, sizeof(path), "/.crosspoint/home_carousel_cache_%d.bin", bookIdx);
  return path;
}

void invalidateCarouselDiskCache() {
  for (int i = 0; i < HomeActivity::kMaxCachedBooks; ++i) {
    const std::string path = carouselCachePath(i);
    if (Storage.exists(path.c_str())) Storage.remove(path.c_str());
  }
  if (Storage.exists(LEGACY_CAROUSEL_CACHE_PATH)) Storage.remove(LEGACY_CAROUSEL_CACHE_PATH);
  if (Storage.exists(CAROUSEL_CACHE_TMP_PATH)) Storage.remove(CAROUSEL_CACHE_TMP_PATH);
}

bool isCarouselCacheHeaderValid(const CarouselCacheHeader& header, uint64_t cacheKeyHash, int bookCount,
                                const GfxRenderer& renderer) {
  return header.magic == CAROUSEL_CACHE_MAGIC && header.version == CAROUSEL_CACHE_VERSION &&
         header.keyHash == cacheKeyHash && header.frameCount == bookCount &&
         header.frameBufferSize == renderer.getBufferSize() && header.screenWidth == renderer.getScreenWidth() &&
         header.screenHeight == renderer.getScreenHeight() && header.centerCoverW == LyraCarouselTheme::kCenterThumbW &&
         header.centerCoverH == LyraCarouselTheme::kCenterThumbH &&
         header.sideCoverW == LyraCarouselTheme::kSideCoverW && header.sideCoverH == LyraCarouselTheme::kSideCoverH;
}

bool readCarouselCacheHeader(FsFile& file, CarouselCacheHeader& header) {
  CarouselCacheHeader readHeader{};
  if (!serialization::tryReadPod(file, readHeader)) {
    return false;
  }
  header = readHeader;
  return true;
}

bool hasValidCarouselDiskCache(const std::vector<RecentBook>& recentBooks, const GfxRenderer& renderer, int bookIdx) {
  const int bookCount = static_cast<int>(recentBooks.size());
  if (bookIdx < 0 || bookIdx >= bookCount) return false;

  std::string cacheKey;
  uint64_t cacheKeyHash = 0;
  buildCarouselCacheKey(recentBooks, renderer, cacheKey, cacheKeyHash);

  FsFile cacheFile;
  if (!Storage.openFileForRead("HOME", carouselCachePath(bookIdx), cacheFile)) {
    return false;
  }

  CarouselCacheHeader header{};
  const bool readOk = readCarouselCacheHeader(cacheFile, header);
  cacheFile.close();
  return readOk && isCarouselCacheHeaderValid(header, cacheKeyHash, bookCount, renderer);
}

int getVisibleRecentBookCount(const std::vector<RecentBook>& recentBooks) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  return std::min(static_cast<int>(recentBooks.size()), metrics.homeRecentBooksCount);
}

int getHomeMenuSelectionOffset(const std::vector<RecentBook>& recentBooks) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  return metrics.homeContinueReadingInMenu ? 0 : getVisibleRecentBookCount(recentBooks);
}

}  // namespace

// ---------------------------------------------------------------------------
// Static carousel frame cache — survives HomeActivity re-creation so that
// returning to home (e.g. after settings) doesn't re-read covers from SD.
// Freed explicitly in openHomeBook() before entering the reader.
// ---------------------------------------------------------------------------
namespace {
class CarouselCache {
 public:
  // One frame is 48 KB on current panels. Keep it out of the C3's constrained
  // internal heap whenever PSRAM is available; the owning buffers are static
  // because this cache deliberately survives HomeActivity recreation.
  HeapByteBuffer frameStorage[HomeActivity::kCarouselFrameCount];
  uint8_t* frames[HomeActivity::kCarouselFrameCount] = {};
  int frameBookIdx[HomeActivity::kCarouselFrameCount] = {-1};
  int frameCount = 0;
  int lastCenterIdx = -1;
  std::string key;
  uint64_t keyHash = 0;

  int findFrameSlot(int bookIdx) const {
    for (int i = 0; i < HomeActivity::kCarouselFrameCount; ++i) {
      if (frameBookIdx[i] == bookIdx && frames[i] != nullptr) return i;
    }
    return -1;
  }

  void invalidate() {
    for (int i = 0; i < HomeActivity::kCarouselFrameCount; ++i) {
      frameStorage[i].reset();
      frames[i] = nullptr;
      frameBookIdx[i] = -1;
    }
    frameCount = 0;
    lastCenterIdx = -1;
    key.clear();
    keyHash = 0;
  }
};

CarouselCache gCarouselCache;
}  // namespace

static_assert(HomeActivity::kMaxCachedBooks >= LyraCarouselMetrics::values.homeRecentBooksCount,
              "kMaxCachedBooks must cover all carousel slots");

int HomeActivity::getMenuItemCount() const {
  if (coverGridUi) {
    return static_cast<int>(recentBooks.size()) +
           CoverGridHomeUi::tabCount(hasPlugins, BOOKORBIT_STORE.hasCredentials());
  }
  // How many positions the selector can occupy: the selectable book rows, when the theme
  // shows them separately, plus the menu itself.
  //
  // Counted from the very list that gets drawn rather than tallied by hand
  const auto& metrics = UITheme::getInstance().getMetrics();
  const bool includeContinueReading = metrics.homeContinueReadingInMenu && !recentBooks.empty();
  const int bookRows = !metrics.homeContinueReadingInMenu && !recentBooks.empty() ? getVisibleRecentBookCount() : 0;
  const HomeMenuEntries menuItems =
      buildSelectableHomeMenuItems(hasPlugins, hasReadingStats, hasBookmarks, hasClippings, includeContinueReading);
  return bookRows + menuItems.size();
}

void HomeActivity::loadRecentBooks(int maxBooks) {
  recentBooks.clear();
  const auto& books = RECENT_BOOKS.getBooks();
  recentBooks.reserve(coverGridUi ? maxBooks : std::min(static_cast<int>(books.size()), maxBooks));

  for (const RecentBook& storedBook : books) {
    // Limit to maximum number of recent books
    if (recentBooks.size() >= maxBooks) {
      break;
    }

    // Keep the first available file as Continue Reading, even when it is an export.
    if (!recentBooks.empty() && (library::isRootGeneratedLibraryFile(storedBook.path) ||
                                 library::isLibraryResourceDirectory(storedBook.path))) {
      continue;
    }
    RecentBook book = storedBook;
    if (RecentBooksStore::isMissing(book)) {
      continue;
    }

    ensureReusableCoverPath(book);
    recentBooks.push_back(book);
  }
}

bool HomeActivity::loadCoverGridThumbnails() {
  recentsLoading = true;
  bool showingLoading = false;
  bool pathsChanged = false;
  Rect popupRect;
  for (size_t i = 0; i < recentBooks.size(); ++i) {
    auto& book = recentBooks[i];
    if (book.coverState == RecentBook::CoverState::Missing || !Storage.exists(book.path.c_str())) continue;
    const int width = coverGridUi->thumbWidthFor(i);
    const int height = coverGridUi->thumbHeightFor(i);
    if (book.coverBmpPath.empty()) {
      if (FsHelpers::hasEpubExtension(book.path)) {
        auto epub = makeUniqueNoThrow<Epub>(book.path, "/.crosspoint");
        if (epub) book.coverBmpPath = epub->getThumbBmpPath();
      } else if (FsHelpers::hasXtcExtension(book.path)) {
        auto xtc = makeUniqueNoThrow<Xtc>(book.path, "/.crosspoint");
        if (xtc) book.coverBmpPath = xtc->getThumbBmpPath();
      }
      pathsChanged = pathsChanged || !book.coverBmpPath.empty();
    }
    const std::string thumbPath =
        coverGridThumbnailPath(UITheme::getCoverThumbPath(book.coverBmpPath, width, height, false));
    if (thumbPath.empty()) continue;
    FsFile thumbFile;
    if (Storage.exists(thumbPath.c_str()) && Storage.openFileForRead("HOME", thumbPath, thumbFile)) {
      Bitmap thumb(thumbFile);
      const bool matches =
          thumb.parseHeaders() == BmpReaderError::Ok && thumb.is1Bit() && thumb.getWidth() == width &&
          thumb.getHeight() == height && thumb.rewindToData() == BmpReaderError::Ok &&
          thumbFile.position() + static_cast<uint64_t>(thumb.getRowBytes()) * height <= thumbFile.size();
      thumbFile.close();
      if (matches) continue;
      // An interrupted write may have a correct header but no usable pixels.
      Storage.remove(thumbPath.c_str());
    }
    if (!showingLoading) {
      showingLoading = true;
      popupRect = GUI.drawPopup(renderer, tr(STR_LOADING));
    }
    // fillPopupProgress() refreshes the panel itself.
    GUI.fillPopupProgress(renderer, popupRect, static_cast<int>(100 * i / std::max<size_t>(1, recentBooks.size())));
    if (FsHelpers::hasEpubExtension(book.path)) {
      auto epub = makeUniqueNoThrow<Epub>(book.path, "/.crosspoint");
      if (!epub) {
        LOG_ERR("HOME", "Cannot allocate EPUB for cover grid thumbnail");
        continue;
      }
      if (!epub->generateCoverGridThumbnail(width, height, &renderer, SETTINGS.getReaderFontId())) {
        LOG_ERR("HOME", "Cannot create cover grid thumbnail: %s", book.path.c_str());
      }
    } else if (FsHelpers::hasXtcExtension(book.path)) {
      auto xtc = makeUniqueNoThrow<Xtc>(book.path, "/.crosspoint");
      if (!xtc) {
        LOG_ERR("HOME", "Cannot allocate XTC for cover grid thumbnail");
        continue;
      }
      if (xtc->load()) xtc->generateThumbBmp(static_cast<uint16_t>(width), static_cast<uint16_t>(height), true);
    }
  }
  recentsLoaded = true;
  recentsLoading = false;
  // The loading popup or newly resolved artwork must be replaced by a repaint.
  return showingLoading || pathsChanged;
}

void HomeActivity::loadAllBookStats() {
#if LOG_LEVEL >= 2
  const auto start = millis();
#endif
  const int count = std::min(static_cast<int>(recentBooks.size()), kMaxCachedBooks);
  for (int i = 0; i < count; ++i) {
    cachedBookStats[i] = RecentBookData::loadStats(recentBooks[i]);
    cachedBookProgress[i] = RecentBookData::loadProgress(recentBooks[i]);
  }
  bookStatsCached = true;
  LOG_DBG("HOME", "carousel: cached stats/progress for %d book(s) in %lums", count, millis() - start);
}

void HomeActivity::loadRecentCovers(int coverHeight) {
  recentsLoading = true;
  bool showingLoading = false;
  Rect popupRect;
  // Every thumbnail generation path shows progress before its ZIP/image work.
  auto showLoadingProgress = [&](const int value) {
    if (!showingLoading) {
      showingLoading = true;
      // Thumbnail generation may need a 32 KB contiguous inflate buffer. The
      // Home cover snapshot is only a redraw cache, so release it before ZIP
      // work. Keep it when every thumbnail already exists: navigation can then
      // restore the cover from RAM instead of decoding it from SD again.
      if (coverBuffer) {
        freeCoverBuffer();
        coverRendered = false;
      }
      popupRect = GUI.drawPopup(renderer, tr(STR_LOADING));
    }
    GUI.fillPopupProgress(renderer, popupRect, std::clamp(value, 0, 100));  // refreshes the panel itself
  };

  const bool isCarouselTheme =
      static_cast<CrossPointSettings::UI_THEME>(SETTINGS.uiTheme) == CrossPointSettings::UI_THEME::LYRA_CAROUSEL;
  const bool isMinimal = isMinimalTheme();
  const bool isDashboard = isDashboardTheme();
  const Rect homeCover = isDashboard ? DashboardTheme::getHomeCoverRect(renderer)
                                     : (isMinimal ? MinimalTheme::getHomeCoverRect(renderer) : Rect{});
  const size_t recentBookCount = recentBooks.size();
  // Home only loads kMaxCachedBooks recents; fixed storage avoids an aborting std::vector allocation on low heap.
  std::array<char, kMaxCachedBooks> bookUpdated{};
  const int progressIncrement = 90 / static_cast<int>(std::max<size_t>(1, recentBookCount));

  int progress = 0;
  for (size_t bookIdx = 0; bookIdx < recentBooks.size(); ++bookIdx) {
    RecentBook& book = recentBooks[bookIdx];
    if (!Storage.exists(book.path.c_str())) {
      progress++;
      continue;
    }
    ensureReusableCoverPath(book);
    if (!book.coverBmpPath.empty()) {
      if (isCarouselTheme) {
        // For carousel: generate exact-size thumbnails for the center image rect and side slots.
        // Load the source image once even when both sizes are missing.
        const std::string centerPath = UITheme::getCoverThumbPath(book.coverBmpPath, LyraCarouselTheme::kCenterThumbW,
                                                                  LyraCarouselTheme::kCenterThumbH);
        const std::string sidePath = UITheme::getCoverThumbPath(book.coverBmpPath, LyraCarouselTheme::kSideCoverW,
                                                                LyraCarouselTheme::kSideCoverH);
        const bool centerMissing = !Storage.exists(centerPath.c_str());
        const bool sideMissing = !Storage.exists(sidePath.c_str());

        if (centerMissing || sideMissing) {
          if (FsHelpers::hasEpubExtension(book.path)) {
            Epub epub(book.path, "/.crosspoint");
            showLoadingProgress(10 + progress * progressIncrement);
            if (!epub.load(true, true, Epub::XLocationLoadMode::Skip)) {
              LOG_ERR("HOME", "carousel: failed to load EPUB cache for thumb generation: %s", book.path.c_str());
              coverRendered = false;
              requestUpdate();
              progress++;
              continue;
            }
            const int fontId = SETTINGS.getReaderFontId();
            const bool paired = centerMissing && sideMissing &&
                                epub.tryGenerateJpegThumbPair(
                                    LyraCarouselTheme::kCenterThumbW, LyraCarouselTheme::kCenterThumbH,
                                    LyraCarouselTheme::kSideCoverW, LyraCarouselTheme::kSideCoverH, renderer, fontId);
            bool success = true;
            if (!paired && centerMissing)
              success = epub.generateThumbBmp(LyraCarouselTheme::kCenterThumbW, LyraCarouselTheme::kCenterThumbH,
                                              &renderer, fontId);
            if (!paired && sideMissing)
              success = epub.generateThumbBmp(LyraCarouselTheme::kSideCoverW, LyraCarouselTheme::kSideCoverH, &renderer,
                                              fontId) &&
                        success;
            if (!success) {
              if (!epub.hasCoverImage()) markCoverMissing(book);
            } else if (bookIdx < bookUpdated.size()) {
              bookUpdated[bookIdx] = true;
            }
            coverRendered = false;
            requestUpdate();
          } else if (FsHelpers::hasXtcExtension(book.path)) {
            Xtc xtc(book.path, "/.crosspoint");
            if (xtc.load()) {
              showLoadingProgress(10 + progress * progressIncrement);
              bool success = true;
              if (centerMissing)
                success =
                    xtc.generateThumbBmp(LyraCarouselTheme::kCenterThumbW, LyraCarouselTheme::kCenterThumbH) && success;
              if (sideMissing)
                success =
                    xtc.generateThumbBmp(LyraCarouselTheme::kSideCoverW, LyraCarouselTheme::kSideCoverH) && success;
              if (success) {
                if (bookIdx < bookUpdated.size()) bookUpdated[bookIdx] = true;
              }
              coverRendered = false;
              requestUpdate();
            }
          }
        }
      } else {
        // Non-carousel: generate the active theme's thumbnail size.
        const bool supportsExactHomeThumb =
            FsHelpers::hasEpubExtension(book.path) || FsHelpers::hasXtcExtension(book.path);
        const bool useExactHomeThumb = (isDashboard || isMinimal) && supportsExactHomeThumb;
        // Never pass fully clipped bounds to converters: zero dimensions select
        // their default thumbnail size instead of the layout's image size.
        if (useExactHomeThumb && (homeCover.width <= 0 || homeCover.height <= 0)) continue;
        const std::string coverPath = useExactHomeThumb ? exactHomeCoverPath(book, homeCover)
                                                        : UITheme::getCoverThumbPath(book.coverBmpPath, coverHeight);
        if (coverPath.empty() || !Storage.exists(coverPath.c_str())) {
          if (FsHelpers::hasEpubExtension(book.path)) {
            Epub epub(book.path, "/.crosspoint");
            showLoadingProgress(10 + progress * progressIncrement);
            if (!epub.load(true, true, Epub::XLocationLoadMode::Skip)) {
              LOG_ERR("HOME", "failed to load EPUB cache for thumb generation: %s", book.path.c_str());
              coverRendered = false;
              requestUpdate();
              progress++;
              continue;
            }
            const bool success = useExactHomeThumb
                                     ? epub.generateAdaptiveThumbBmp(homeCover.width, homeCover.height, &renderer,
                                                                     SETTINGS.getReaderFontId())
                                     : epub.generateThumbBmp(0, coverHeight, &renderer, SETTINGS.getReaderFontId());
            if (!success) {
              if (!epub.hasCoverImage()) markCoverMissing(book);
            } else if (bookIdx < bookUpdated.size()) {
              bookUpdated[bookIdx] = true;  // non-carousel path reuses same tracking
            }
            coverRendered = false;
            requestUpdate();
          } else if (FsHelpers::hasXtcExtension(book.path)) {
            Xtc xtc(book.path, "/.crosspoint");
            if (xtc.load()) {
              showLoadingProgress(10 + progress * progressIncrement);
              const bool success = useExactHomeThumb ? xtc.generateThumbBmp(static_cast<uint16_t>(homeCover.width),
                                                                            static_cast<uint16_t>(homeCover.height))
                                                     : xtc.generateThumbBmp(coverHeight);
              if (success) {
                if (bookIdx < bookUpdated.size()) bookUpdated[bookIdx] = true;
              }
              coverRendered = false;
              requestUpdate();
            }
          }
        }
      }
    }
    progress++;
  }

  recentsLoaded = true;
  recentsLoading = false;

  if (isCarouselTheme && std::any_of(bookUpdated.begin(), bookUpdated.end(), [](char updated) { return updated; })) {
    // A changed cover affects the centre and side artwork in every position.
    // Rebuild only the viewed position; other positions remain lazy.
    invalidateCarouselDiskCache();
    freeCarouselFrames();
    gCarouselCache.invalidate();
    preRenderCarouselFrames();
    requestUpdate();
  }
}

void HomeActivity::onEnter() {
  {
    RenderLock lock(*this);
    filenameFontSystem.refreshIfLoaded(renderer);
  }

  Activity::onEnter();

  hasPlugins = SETTINGS.pluginsEnabled != 0;
  if (UITheme::hasCoverGridHome()) {
    coverGridUi = makeUniqueNoThrow<CoverGridHomeUi>(renderer);
    if (!coverGridUi) LOG_ERR("HOME", "Cannot allocate cover grid UI; using standard Home");
  } else if (UITheme::hasBookOrbitHome()) {
    bookOrbitUi = makeUniqueNoThrow<BookOrbitHomeUi>(renderer, mappedInput);
    if (!bookOrbitUi) LOG_ERR("HOME", "Cannot allocate BookOrbit Home; using Minimal");
  }
  const bool isCarouselTheme =
      static_cast<CrossPointSettings::UI_THEME>(SETTINGS.uiTheme) == CrossPointSettings::UI_THEME::LYRA_CAROUSEL;

  // Check if any books have bookmarks (directory scan only, no file parsing)
  hasBookmarks = BookmarkStore::hasAnyBookmarks();
  hasClippings = ClippingStore::hasAnyClippings();

  selectorIndex = 0;
  lastCarouselBookIndex = 0;
  carouselCoverTouchDownIndex = -1;
  carouselCoverTouchDownWasSelected = false;
  carouselMenuTouchDownIndex = -1;
  minimalMenuOpen = false;
  minimalSuppressInitialFrontRelease = usesMinimalHomeInteraction();
  backPressSeen = false;
  minimalMenuIndex = 0;
  minimalHomeNavIndex = -1;
  carouselFramesReady = false;
  carouselWarmupPending = isCarouselTheme;

  const auto& metrics = UITheme::getInstance().getMetrics();
  const int recentBooksToLoad =
      coverGridUi   ? CoverGridHomeUi::MAX_BOOKS
      : bookOrbitUi ? BookOrbitHomeUi::MAX_BOOKS
                    : std::min(kMaxCachedBooks, std::max(metrics.homeRecentBooksCount, HOME_BOOK_SWAP_RECENT_COUNT));
  RECENT_BOOKS.ensureLoaded();
  loadRecentBooks(recentBooksToLoad);
  gridHasContinueReading = !recentBooks.empty();

  const auto selectInitialBook = [this, &metrics](const std::string& path) {
    if (path.empty()) {
      return false;
    }

    const auto selected =
        std::find_if(recentBooks.begin(), recentBooks.end(), [&](const RecentBook& book) { return book.path == path; });
    if (selected == recentBooks.end()) return false;
    if (metrics.homeRecentBooksCount == 1 && selected != recentBooks.begin() && !coverGridUi) {
      std::rotate(recentBooks.begin(), selected, recentBooks.end());
      selectorIndex = 0;
    } else {
      selectorIndex = static_cast<int>(selected - recentBooks.begin());
    }
    lastCarouselBookIndex = selectorIndex;
    return true;
  };

  if (!selectInitialBook(initialBookPath)) {
    selectInitialBook(APP_STATE.openEpubPath);
  }

  globalStats = GlobalReadingStats::load();
  showAllDevicesStats = GlobalReadingStats::hasSyncedStats();
  allDevicesGlobalStats = showAllDevicesStats ? GlobalReadingStats::loadAggregated(globalStats) : globalStats;
  if (isCarouselTheme) {
    loadAllBookStats();
  }
  updateHighlightedBookContext(bookOrbitUi != nullptr);
  if (bookOrbitUi) beginBookOrbitUi();

  if (coverGridUi) {
    const bool hasBookOrbit = BOOKORBIT_STORE.hasCredentials();
    auto initialTab = CoverGridHomeUi::Tab::Count;
    switch (initialMenuItem) {
      case HomeMenuItem::FILE_BROWSER:
        initialTab = CoverGridHomeUi::Tab::Files;
        break;
      case HomeMenuItem::LIBRARY:
        initialTab = CoverGridHomeUi::Tab::Library;
        break;
      case HomeMenuItem::PLUGINS:
        initialTab = CoverGridHomeUi::Tab::Plugins;
        break;
      case HomeMenuItem::BOOKORBIT_BROWSER:
        initialTab = CoverGridHomeUi::Tab::BookOrbit;
        break;
      case HomeMenuItem::FILE_TRANSFER:
        initialTab = CoverGridHomeUi::Tab::Transfer;
        break;
      case HomeMenuItem::SETTINGS_MENU:
        initialTab = CoverGridHomeUi::Tab::Settings;
        break;
      case HomeMenuItem::NONE:
        break;
    }
    const int tabPosition = CoverGridHomeUi::tabPosition(initialTab, hasPlugins, hasBookOrbit);
    if (tabPosition >= 0) selectorIndex = static_cast<int>(recentBooks.size()) + tabPosition;
    coverGridUi->begin(recentBooks, hasPlugins, hasBookOrbit, gridHasContinueReading,
                       gridHasContinueReading ? RecentBookData::loadProgress(recentBooks.front()) : -1.0f);
  } else if (initialMenuItem != HomeMenuItem::NONE && !bookOrbitUi) {
    const bool includeContinueReading = metrics.homeContinueReadingInMenu && !recentBooks.empty();
    const auto menuItems =
        buildSelectableHomeMenuItems(hasPlugins, hasReadingStats, hasBookmarks, hasClippings, includeContinueReading);
    const int menuIndex = findMenuActionIndex(menuItems, homeActionForInitialMenuItem(initialMenuItem));
    if (menuIndex >= 0) {
      selectorIndex = getHomeMenuSelectionOffset(recentBooks) + menuIndex;
    }
  }

  if (usesMinimalHomeInteraction() && initialMenuItem == HomeMenuItem::PLUGINS && hasPlugins) {
    minimalMenuOpen = true;
    const auto menuItems = buildMinimalMenuItems(hasPlugins, hasReadingStats, hasBookmarks, hasClippings);
    minimalMenuIndex = findMenuActionIndex(menuItems, HomeMenuAction::Plugins);
  }

  if (isCarouselTheme && hasValidCarouselDiskCache(recentBooks, renderer, getHighlightedBookIndex())) {
    preRenderCarouselFrames();
  }

  requestUpdate();
}

int HomeActivity::getHighlightedBookIndex() const {
  if (recentBooks.empty()) {
    return -1;
  }

  if (coverGridUi) {
    return selectorIndex < static_cast<int>(recentBooks.size()) ? selectorIndex : 0;
  }

  const int visibleBookCount = getVisibleRecentBookCount();
  const int highlightedBookIdx = (selectorIndex < visibleBookCount) ? selectorIndex : lastCarouselBookIndex;
  return std::clamp(highlightedBookIdx, 0, visibleBookCount - 1);
}

int HomeActivity::getVisibleRecentBookCount() const {
  return coverGridUi ? static_cast<int>(recentBooks.size()) : ::getVisibleRecentBookCount(recentBooks);
}

bool HomeActivity::canSwapHomeBook() const {
  return !coverGridUi && UITheme::getInstance().getMetrics().homeRecentBooksCount == 1 && recentBooks.size() > 1;
}

void HomeActivity::showNextRecentBookOnHome() {
  if (!canSwapHomeBook()) {
    return;
  }

  heldCoverIndex = -1;
  std::rotate(recentBooks.begin(), recentBooks.begin() + 1, recentBooks.end());
  selectorIndex = 0;
  lastCarouselBookIndex = 0;
  bookStatsCached = false;
  updateHighlightedBookContext();
  invalidateCoverCache();
  requestUpdate();
}

std::string HomeActivity::getCurrentBookPath() const {
  const int idx = getHighlightedBookIndex();
  return idx >= 0 ? recentBooks[idx].path : std::string{};
}

std::string HomeActivity::getCurrentBookTitle() const {
  const int idx = getHighlightedBookIndex();
  return idx >= 0 ? recentBooks[idx].title : std::string{};
}

std::unique_ptr<Activity> HomeActivity::createFrontlightReadingStatsActivity() {
  const std::string path = APP_STATE.openEpubPath;
  const bool validEpub = FsHelpers::hasEpubExtension(path) && Storage.exists(path.c_str());
  std::string title = tr(STR_READING_STATS);
  float progress = -1.0f;
  if (validEpub) {
    const auto recent = std::find_if(recentBooks.begin(), recentBooks.end(),
                                     [&path](const RecentBook& book) { return book.path == path; });
    if (recent != recentBooks.end()) {
      title = recent->title;
      progress = RecentBookProgress::loadCachedEpubPercent(*recent);
    } else {
      const size_t slash = path.find_last_of('/');
      title = slash == std::string::npos ? path : path.substr(slash + 1);
    }
  }
  const std::string cachePath = validEpub ? Epub::cachePathForFilePath(path, "/.crosspoint") : std::string{};
  const bool showBookStats = validEpub && BookStatsTracking::isEnabled(cachePath);
  const BookReadingStats bookStats = showBookStats ? BookReadingStats::load(cachePath) : BookReadingStats{};
  if (!SETTINGS.shouldTrackReadingStats()) return {};
  if (!showBookStats) {
    title = tr(STR_READING_STATS);
    progress = -1.0f;
  }
  const GlobalReadingStats deviceStats = GlobalReadingStats::load();
  auto activity = GlobalReadingStats::hasSyncedStats()
                      ? makeUniqueNoThrow<BookStatsActivity>(
                            renderer, mappedInput, title, showBookStats ? cachePath : std::string{}, bookStats,
                            progress, false, 0, deviceStats, GlobalReadingStats::loadAggregated(deviceStats))
                      : makeUniqueNoThrow<BookStatsActivity>(renderer, mappedInput, title,
                                                             showBookStats ? cachePath : std::string{}, bookStats,
                                                             progress, false, 0, deviceStats);
  if (activity && showBookStats) activity->setSyncBookPath(path);
  return activity;
}

void HomeActivity::onFrontlightPanelOpened() {
  insetsBeforeFrontlightPanel = renderer.getViewableInsets();
  themeBeforeFrontlightPanel = SETTINGS.uiTheme;
  scaleBeforeFrontlightPanel = SETTINGS.uiScale;
  filenameFontBeforeFrontlightPanel = filenameFontSystem.fingerprint();
  statusSizeBeforeFrontlightPanel = SETTINGS.displayStatusBarTextSize;
  // Save the selection before changed theme metrics can reinterpret its index.
  initialBookPath = getCurrentBookPath();
}

void HomeActivity::onFrontlightPanelClosed() {
  if (themeBeforeFrontlightPanel != SETTINGS.uiTheme || scaleBeforeFrontlightPanel != SETTINGS.uiScale ||
      filenameFontBeforeFrontlightPanel != filenameFontSystem.fingerprint() ||
      statusSizeBeforeFrontlightPanel != SETTINGS.displayStatusBarTextSize ||
      insetsBeforeFrontlightPanel != renderer.getViewableInsets()) {
    // Drawer Settings keeps Home alive. Recreate its theme-specific controls,
    // cover snapshots and thumbnail loading state through the normal lifecycle.
    // ActivityManager owns the replacement; its heavy caches allocate onEnter,
    // after the outgoing Home has released its buffers in onExit.
    auto home = makeUniqueNoThrow<HomeActivity>(renderer, mappedInput, HomeMenuItem::NONE, HalDisplay::FAST_REFRESH,
                                                initialBookPath);
    if (home) {
      activityManager.replaceActivity(std::move(home));
      return;
    }
    LOG_ERR("HOME", "Cannot rebuild Home after layout change");
  }
  globalStats = GlobalReadingStats::load();
  showAllDevicesStats = GlobalReadingStats::hasSyncedStats();
  allDevicesGlobalStats = showAllDevicesStats ? GlobalReadingStats::loadAggregated(globalStats) : globalStats;
  bookStatsCached = false;
  // ActivityManager's pop path calls this hook under the RenderLock, which is
  // not recursive: locking it again here hangs the main loop for good (#107).
  updateHighlightedBookContext(true, RenderLockHeld::Yes);
  requestUpdate();
}

void HomeActivity::updateHighlightedBookContext(const bool allowChapterTitleRead, const RenderLockHeld lockHeld) {
  currentBookStats = BookReadingStats{};
  currentBookProgressPercent = -1.0f;
  currentBookChapterTitle.clear();

  const int idx = getHighlightedBookIndex();
  const bool useCachedStats = idx >= 0 && bookStatsCached && idx < kMaxCachedBooks;
  if (idx >= 0) {
    const RecentBook& book = recentBooks[idx];
    const bool isEpub = FsHelpers::hasEpubExtension(book.path);
    const bool loadChapterTitle = isDashboardTheme() || UITheme::hasBookOrbitHome();
    if (useCachedStats) {
      currentBookStats = RecentBookData::visibleStats(book, cachedBookStats[idx]);
      currentBookProgressPercent = cachedBookProgress[idx];
      if (allowChapterTitleRead && loadChapterTitle && isEpub) {
        currentBookChapterTitle = RecentBookData::loadEpubChapterTitle(book);
      }
    } else {
      currentBookStats = RecentBookData::loadStats(book);
      currentBookProgressPercent = RecentBookData::loadProgress(book);
      if (isEpub && allowChapterTitleRead && loadChapterTitle) {
        currentBookChapterTitle = RecentBookData::loadEpubChapterTitle(book);
      }
    }
  }

  hasReadingStats =
      SETTINGS.shouldTrackReadingStats() && (hasAnyBookStats(currentBookStats) || hasAnyGlobalStats(globalStats) ||
                                             (showAllDevicesStats && hasAnyGlobalStats(allDevicesGlobalStats)));

  // After the first paint the render task reads what begin() rewrites.
  if (bookOrbitUi && firstRenderDone) {
    if (lockHeld == RenderLockHeld::Yes) {
      beginBookOrbitUi();
    } else {
      RenderLock lock;
      beginBookOrbitUi();
    }
  }
}

void HomeActivity::beginBookOrbitUi() {
  BookOrbitHomeUi::Source source;
  source.books = &recentBooks;
  source.stats = showAllDevicesStats ? &allDevicesGlobalStats : &globalStats;
  source.currentBookStats = &currentBookStats;
  source.currentBookProgress = currentBookProgressPercent;
  source.chapterTitle = &currentBookChapterTitle;
  source.recentBookCount = RECENT_BOOKS.getBooks().size();
  source.localFinishedBooks = globalStats.completedBooks;
  bookOrbitUi->begin(source);
}

// Home can open while the button that left the previous screen is still down.
bool HomeActivity::waitingForInitialFrontRelease() {
  if (!minimalSuppressInitialFrontRelease) return false;
  if (mappedInput.getReleasedFrontButton() >= 0) {
    minimalSuppressInitialFrontRelease = false;
    return true;
  }
  if (isAnyFrontButtonPressed(mappedInput)) return true;
  minimalSuppressInitialFrontRelease = false;
  return false;
}

void HomeActivity::openMinimalMenu() {
  const auto menuItems = buildMinimalMenuItems(hasPlugins, hasReadingStats, hasBookmarks, hasClippings);
  minimalMenuOpen = true;
  minimalMenuIndex = std::max(0, findMenuActionIndex(menuItems, lastMinimalMenuAction));
  requestUpdate();
}

void HomeActivity::loopBookOrbitHome() {
  if (waitingForInitialFrontRelease()) return;
  // The portal saved pages: a shelf new to the snapshot is fetched now, as after Customize.
  if (BookOrbitHomePagesApi::takeSavedFromPortal() && syncNewBookOrbitShelves()) return;
  if (pendingEditorPopup != EditorPopup::None) {
    showPendingEditorPopup();
    return;
  }
  if (bookOrbitUi->drawing()) {
    loopBookOrbitDrawing();
    return;
  }
  if (bookOrbitUi->editing()) {
    loopBookOrbitEditor();
    return;
  }

  const auto movePage = [this](const int delta) {
    bookOrbitUi->movePage(delta);
    requestUpdate();
  };
  const auto openMenu = [this] { openMinimalMenu(); };

  int tapped = -1;
  if (mappedInput.wasItemTapped(tapped)) {
    if (tapped == BookOrbitHomeUi::TAP_PREVIOUS_PAGE) {
      movePage(-1);
    } else if (tapped == BookOrbitHomeUi::TAP_NEXT_PAGE) {
      movePage(1);
    } else if (const auto* stop = bookOrbitUi->stopAt(tapped)) {
      activateBookOrbitStop(*stop);
    }
    return;
  }
  switch (mappedInput.wasSwipe()) {
    case MappedInputManager::SwipeDir::Left:
      movePage(1);
      return;
    case MappedInputManager::SwipeDir::Right:
      movePage(-1);
      return;
    case MappedInputManager::SwipeDir::Up:
      openMenu();
      return;
    case MappedInputManager::SwipeDir::Down:
      onSettingsOpen();
      return;
    case MappedInputManager::SwipeDir::None:
      break;
  }

  // A press seen here: the release that left the previous screen can arrive after Home opens.
  if (mappedInput.wasPressed(MappedInputManager::Button::Back)) backPressSeen = true;
  if (mappedInput.wasReleased(MappedInputManager::Button::Back) && backPressSeen) {
    openMenu();
    return;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    if (const auto* stop = bookOrbitUi->selectedStop()) activateBookOrbitStop(*stop);
    return;
  }
  // Left and Right turn pages, as swipes do; Up and Down walk the tiles of the page.
  if (mappedInput.wasPressed(MappedInputManager::Button::Left)) {
    movePage(-1);
    return;
  }
  if (mappedInput.wasPressed(MappedInputManager::Button::Right)) {
    movePage(1);
    return;
  }
  const auto moveSelection = [this](const int delta) {
    bookOrbitUi->moveSelection(delta);
    requestUpdate();
  };
  buttonNavigator.onPressAndContinuous({MappedInputManager::Button::Up}, [&] { moveSelection(-1); });
  buttonNavigator.onPressAndContinuous({MappedInputManager::Button::Down}, [&] { moveSelection(1); });
}

namespace {
// The Customize popup's choices, those that apply to the page on screen.
enum class CustomizeChoice : uint8_t { Edit, Rename, Reset, MoveLeft, MoveRight, Add, Delete, Layouts, Restore };
constexpr int kCustomizeChoiceCount = static_cast<int>(CustomizeChoice::Restore) + 1;

// A row of the widget list: a widget, or a shelf of that kind.
struct PickerRow {
  BookOrbitHomePages::Widget widget;
  BookOrbitHomeShelfKind shelf;
};

// The widget list's order: reading, then statistics, then the library, its shelves first.
// Collection and SmartScope open the list of those the last refresh saved.
constexpr PickerRow kPickerRows[] = {
    {BookOrbitHomePages::Widget::None, {}},
    {BookOrbitHomePages::Widget::CurrentBook, {}},
    {BookOrbitHomePages::Widget::AlsoReading, {}},
    {BookOrbitHomePages::Widget::Forecast, {}},
    {BookOrbitHomePages::Widget::Highlight, {}},
    {BookOrbitHomePages::Widget::Streak, {}},
    {BookOrbitHomePages::Widget::Week, {}},
    {BookOrbitHomePages::Widget::Goal, {}},
    {BookOrbitHomePages::Widget::Year, {}},
    {BookOrbitHomePages::Widget::TimeOfDay, {}},
    {BookOrbitHomePages::Widget::Weekdays, {}},
    {BookOrbitHomePages::Widget::Records, {}},
    {BookOrbitHomePages::Widget::Activity, {}},
    {BookOrbitHomePages::Widget::Badge, {}},
    {BookOrbitHomePages::Widget::Shelf, BookOrbitHomeShelfKind::DISCOVER},
    {BookOrbitHomePages::Widget::Shelf, BookOrbitHomeShelfKind::RECENTLY_ADDED},
    {BookOrbitHomePages::Widget::Shelf, BookOrbitHomeShelfKind::WANT_TO_READ},
    {BookOrbitHomePages::Widget::Shelf, BookOrbitHomeShelfKind::COLLECTION},
    {BookOrbitHomePages::Widget::Shelf, BookOrbitHomeShelfKind::SMART_SCOPE},
    {BookOrbitHomePages::Widget::Catalog, {}},
    {BookOrbitHomePages::Widget::Authors, {}},
    {BookOrbitHomePages::Widget::Series, {}},
    {BookOrbitHomePages::Widget::Card, {}},
    {BookOrbitHomePages::Widget::BookOrbit, {}},
};
constexpr int kPickerCount = static_cast<int>(sizeof(kPickerRows) / sizeof(kPickerRows[0]));
static_assert(kPickerCount == static_cast<int>(BookOrbitHomePages::Widget::Count) - 1 + BOOKORBIT_HOME_SHELF_KIND_COUNT,
              "Every widget, each kind of shelf, and Empty");

// What a new page starts from, in the order the list offers them.
constexpr BookOrbitHomePages::Template kNewPageTemplates[] = {
    BookOrbitHomePages::Template::Empty, BookOrbitHomePages::Template::Library, BookOrbitHomePages::Template::Stats};
constexpr int kNewPageTemplateCount = static_cast<int>(sizeof(kNewPageTemplates) / sizeof(kNewPageTemplates[0]));

// The tile sizes a layout's cell takes, as the widgets draw them.
struct TileSize {
  uint8_t columns;
  uint8_t rows;
};
constexpr TileSize kTileSizes[] = {{1, 1}, {2, 1}, {4, 1}, {2, 2}, {4, 2}};
constexpr int kTileSizeCount = static_cast<int>(sizeof(kTileSizes) / sizeof(kTileSizes[0]));
}  // namespace

// Opens over the menu, which closes once a choice is made. Every choice but Edit, Reset
// and the moves opens a list or the keyboard once the popup has closed; a move opens the
// popup again on it, so that Confirm moves the page on.
void HomeActivity::openBookOrbitCustomize(const int selectedMove) {
  if (!bookOrbitUi) return;
  std::array<CustomizeChoice, kCustomizeChoiceCount> choices{};
  std::array<const char*, kCustomizeChoiceCount> labels{};
  int count = 0;
  int selected = 0;
  const auto offer = [&](const CustomizeChoice choice, const StrId label) {
    choices[static_cast<size_t>(count)] = choice;
    labels[static_cast<size_t>(count++)] = I18N.get(label);
  };
  const auto offerMove = [&](const CustomizeChoice choice, const int delta, const StrId label) {
    if (bookOrbitUi->pageMoveTarget(delta) < 0) return;
    // The way the page last moved, or the other one once it reached an end.
    if (selectedMove != 0 && (delta == selectedMove || selected == 0)) selected = count;
    offer(choice, label);
  };
  const bool home = bookOrbitUi->isHomePage();
  offer(CustomizeChoice::Edit, StrId::STR_HOME_EDIT_PAGE);
  if (!home) offer(CustomizeChoice::Rename, StrId::STR_HOME_RENAME_PAGE);
  if (bookOrbitUi->pageCustomised()) offer(CustomizeChoice::Reset, StrId::STR_HOME_RESET_PAGE);
  offerMove(CustomizeChoice::MoveLeft, -1, StrId::STR_HOME_MOVE_PAGE_LEFT);
  offerMove(CustomizeChoice::MoveRight, 1, StrId::STR_HOME_MOVE_PAGE_RIGHT);
  if (bookOrbitUi->canAddPage()) offer(CustomizeChoice::Add, StrId::STR_HOME_ADD_PAGE);
  if (!home) offer(CustomizeChoice::Delete, StrId::STR_HOME_DELETE_PAGE);
  offer(CustomizeChoice::Layouts, StrId::STR_HOME_LAYOUTS);
  if (!bookOrbitUi->pagesAreDefault()) offer(CustomizeChoice::Restore, StrId::STR_HOME_RESTORE_PAGES);
  quickActionsPopup.show(tr(STR_HOME_CUSTOMIZE), labels.data(), count, selected, [this, choices](const int index) {
    minimalMenuOpen = false;
    minimalHomeNavIndex = -1;
    const CustomizeChoice choice = choices[static_cast<size_t>(index)];
    switch (choice) {
      case CustomizeChoice::Edit: {
        RenderLock lock;
        bookOrbitUi->startEditing();
        break;
      }
      case CustomizeChoice::MoveLeft:
      case CustomizeChoice::MoveRight: {
        const int delta = choice == CustomizeChoice::MoveLeft ? -1 : 1;
        {
          RenderLock lock;
          const int page = bookOrbitUi->movePageOnScreen(delta);
          if (page >= 0) {
            reloadBookOrbitPages();
            bookOrbitUi->showPage(page);
          }
        }
        pendingPageMove = delta;
        pendingEditorPopup = EditorPopup::Customize;
        break;
      }
      case CustomizeChoice::Restore:
        pendingEditorPopup = EditorPopup::RestorePages;
        break;
      case CustomizeChoice::Reset: {
        {
          RenderLock lock;
          bookOrbitUi->resetPage();
          reloadBookOrbitPages();
        }
        // A page reset to the settings' shelves can list one not fetched.
        if (syncNewBookOrbitShelves()) return;
        break;
      }
      case CustomizeChoice::Rename:
        pendingEditorPopup = EditorPopup::RenamePage;
        break;
      case CustomizeChoice::Add:
        pendingEditorPopup = EditorPopup::NewPage;
        break;
      case CustomizeChoice::Delete:
        pendingEditorPopup = EditorPopup::DeletePage;
        break;
      case CustomizeChoice::Layouts:
        pendingEditorPopup = EditorPopup::Layouts;
        break;
    }
    requestUpdate();
  });
  requestUpdate();
}

// The pages changed on the card: lay them out again, and prepare the covers they now
// draw. Called under the render lock.
void HomeActivity::reloadBookOrbitPages() {
  beginBookOrbitUi();
  recentsLoaded = false;
}

// Up and Down walk the slots, Left and Right the layouts; Confirm or a tap on a slot
// chooses its widget, and Back or the footer's middle ends the edit.
void HomeActivity::loopBookOrbitEditor() {
  const auto changeLayout = [this](const int delta) {
    {
      RenderLock lock;
      bookOrbitUi->changeLayout(delta);
    }
    requestUpdate();
  };
  int tapped = -1;
  if (mappedInput.wasItemTapped(tapped)) {
    if (tapped == BookOrbitHomeUi::TAP_PREVIOUS_PAGE) {
      changeLayout(-1);
    } else if (tapped == BookOrbitHomeUi::TAP_NEXT_PAGE) {
      changeLayout(1);
    } else if (tapped == BookOrbitHomeUi::TAP_DONE) {
      finishBookOrbitEdit();
    } else if (const auto* stop = bookOrbitUi->stopAt(tapped)) {
      openBookOrbitWidgetPicker(stop->arg);
    }
    return;
  }
  if (mappedInput.wasPressed(MappedInputManager::Button::Back)) backPressSeen = true;
  if (mappedInput.wasReleased(MappedInputManager::Button::Back) && backPressSeen) {
    finishBookOrbitEdit();
    return;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    if (const auto* stop = bookOrbitUi->selectedStop()) openBookOrbitWidgetPicker(stop->arg);
    return;
  }
  if (mappedInput.wasPressed(MappedInputManager::Button::Left)) {
    changeLayout(-1);
    return;
  }
  if (mappedInput.wasPressed(MappedInputManager::Button::Right)) {
    changeLayout(1);
    return;
  }
  const auto moveSelection = [this](const int delta) {
    bookOrbitUi->moveSelection(delta);
    requestUpdate();
  };
  buttonNavigator.onPressAndContinuous({MappedInputManager::Button::Up}, [&] { moveSelection(-1); });
  buttonNavigator.onPressAndContinuous({MappedInputManager::Button::Down}, [&] { moveSelection(1); });
}

// Empty, then every widget, the one in the slot selected.
void HomeActivity::openBookOrbitWidgetPicker(const int slot) {
  std::array<const char*, kPickerCount> labels{};
  int current = 0;
  const BookOrbitHomePages::Widget shown = bookOrbitUi->slotWidget(slot);
  const BookOrbitHomeShelfSource* shelf = bookOrbitUi->slotShelf(slot);
  for (int i = 0; i < kPickerCount; i++) {
    const PickerRow& row = kPickerRows[i];
    const bool isShelf = row.widget == BookOrbitHomePages::Widget::Shelf;
    labels[static_cast<size_t>(i)] =
        I18N.get(isShelf ? BookOrbitHomeText::shelfKindName(row.shelf) : BookOrbitHomeText::widgetName(row.widget));
    if (row.widget == shown && (!isShelf || (shelf != nullptr && shelf->kind == row.shelf))) current = i;
  }
  quickActionsPopup.show(tr(STR_HOME_WIDGET), labels.data(), kPickerCount, current, [this, slot](const int index) {
    const PickerRow& row = kPickerRows[index];
    if (row.widget != BookOrbitHomePages::Widget::Shelf) {
      RenderLock lock;
      bookOrbitUi->setSlotWidget(slot, row.widget);
    } else if (isNamedHomeShelfKind(row.shelf)) {
      pendingEditorPopup =
          row.shelf == BookOrbitHomeShelfKind::COLLECTION ? EditorPopup::Collections : EditorPopup::SmartScopes;
      pendingEditorSlot = slot;
    } else {
      BookOrbitHomeShelfSource source;
      source.kind = row.shelf;
      chooseBookOrbitShelf(slot, source);
    }
    requestUpdate();
  });
  requestUpdate();
}

// The collections or SmartScopes the last refresh saved, the slot's own selected, then
// a refresh of the lists, which saves the page before its network boot.
void HomeActivity::openBookOrbitShelfList(const int slot, const BookOrbitHomeShelfKind kind) {
  BookOrbitHomeStore::loadShelfOptions(kind, shelfOptions);
  const bool canRefresh = BOOKORBIT_STORE.hasCredentials();
  // Pointers into shelfOptions and the translations, which the popup copies: 260 bytes of
  // stack for the longest list, on the main loop.
  std::array<const char*, BookOrbitHomeStore::MAX_SHELF_OPTIONS + 1> labels{};
  const BookOrbitHomeShelfSource* shown = bookOrbitUi->slotShelf(slot);
  int count = 0;
  int current = 0;
  for (const BookOrbitHomeShelfSource& option : shelfOptions) {
    if (shown != nullptr && shown->sameAs(option)) current = count;
    labels[static_cast<size_t>(count++)] = option.name[0] != '\0' ? option.name : option.id;
  }
  const int options = count;
  if (canRefresh) labels[static_cast<size_t>(count++)] = tr(STR_HOME_REFRESH_LISTS);
  const char* title = kind == BookOrbitHomeShelfKind::COLLECTION ? tr(STR_HOME_COLLECTION) : tr(STR_HOME_SMART_SCOPE);
  quickActionsPopup.show(title, labels.data(), count, current, [this, slot, options](const int index) {
    if (index < options) {
      const BookOrbitHomeShelfSource source = shelfOptions[static_cast<size_t>(index)];
      std::vector<BookOrbitHomeShelfSource>().swap(shelfOptions);
      chooseBookOrbitShelf(slot, source);
      requestUpdate();
      return;
    }
    std::vector<BookOrbitHomeShelfSource>().swap(shelfOptions);
    {
      RenderLock lock;
      bookOrbitUi->finishEditing();
    }
    LOG_INF("HOME", "Refreshing the shelf lists from Customize");
    silentRestartToNetwork(NetworkBootTarget::BOOKORBIT_HOME_SHELVES);
  });
  if (options > 0) quickActionsPopup.setDividerAfterOption(options - 1);
  requestUpdate();
}

// Called from a popup's callback: a refusal opens its message once that popup has closed.
void HomeActivity::chooseBookOrbitShelf(const int slot, const BookOrbitHomeShelfSource& source) {
  bool chosen = false;
  {
    RenderLock lock;
    chosen = bookOrbitUi->setSlotShelf(slot, source);
  }
  if (!chosen) pendingEditorPopup = EditorPopup::ShelfLimit;
}

void HomeActivity::showPendingEditorPopup() {
  const EditorPopup popup = pendingEditorPopup;
  pendingEditorPopup = EditorPopup::None;
  switch (popup) {
    case EditorPopup::Customize:
      return openBookOrbitCustomize(pendingPageMove);
    case EditorPopup::Collections:
      return openBookOrbitShelfList(pendingEditorSlot, BookOrbitHomeShelfKind::COLLECTION);
    case EditorPopup::SmartScopes:
      return openBookOrbitShelfList(pendingEditorSlot, BookOrbitHomeShelfKind::SMART_SCOPE);
    case EditorPopup::ShelfLimit:
      return showBookOrbitMessage(StrId::STR_HOME_SHELF_LIMIT);
    case EditorPopup::NewPage:
      return openBookOrbitNewPage();
    case EditorPopup::NamePage:
      return openBookOrbitPageName(false);
    case EditorPopup::RenamePage:
      return openBookOrbitPageName(true);
    case EditorPopup::DeletePage:
      return openBookOrbitPageDeletion();
    case EditorPopup::RestorePages:
      return openBookOrbitRestorePages();
    case EditorPopup::Layouts:
      return openBookOrbitLayouts();
    case EditorPopup::LayoutActions:
      return openBookOrbitLayoutActions(pendingEditorLayout);
    case EditorPopup::LayoutName:
      return openBookOrbitLayoutName(pendingEditorLayout);
    case EditorPopup::LayoutInUse:
      return showBookOrbitMessage(StrId::STR_HOME_LAYOUT_IN_USE);
    case EditorPopup::TileLimit:
      return showBookOrbitMessage(StrId::STR_HOME_TILE_LIMIT);
    case EditorPopup::None:
      break;
  }
}

void HomeActivity::showBookOrbitMessage(const StrId message) {
  const char* ok = tr(STR_OK);
  quickActionsPopup.show(I18N.get(message), &ok, 1, 0, [](int) {});
  requestUpdate();
}

// Saves a changed page, then lays the pages out again; the covers it draws at a new size
// are prepared by the next render, Wi-Fi off.
void HomeActivity::finishBookOrbitEdit() {
  bool saved = false;
  {
    RenderLock lock;
    saved = bookOrbitUi->finishEditing();
    if (saved) reloadBookOrbitPages();
  }
  if (saved && syncNewBookOrbitShelves()) return;
  requestUpdate();
}

// A page now lists a shelf the snapshot lacks: the Home's sync fetches it at once, rather
// than its title waiting alone until the next sleep. True when that restart is under way.
bool HomeActivity::syncNewBookOrbitShelves() {
  if (!BOOKORBIT_STORE.hasCredentials() || bookOrbitUi->shelvesSynced()) return false;
  LOG_INF("HOME", "Home shelves changed: syncing the Home");
  return silentRestartToNetwork(NetworkBootTarget::BOOKORBIT_HOME_REFRESH);
}

// What the new page starts from: the templates a page of which would show now.
void HomeActivity::openBookOrbitNewPage() {
  std::array<BookOrbitHomePages::Template, kNewPageTemplateCount> templates{};
  std::array<const char*, kNewPageTemplateCount> labels{};
  int count = 0;
  for (const BookOrbitHomePages::Template origin : kNewPageTemplates) {
    if (!bookOrbitUi->templateShown(origin)) continue;
    templates[static_cast<size_t>(count)] = origin;
    labels[static_cast<size_t>(count++)] = origin == BookOrbitHomePages::Template::Library ? tr(STR_LIBRARY)
                                           : origin == BookOrbitHomePages::Template::Stats ? tr(STR_HOME_STATS)
                                                                                           : tr(STR_HOME_EMPTY_PAGE);
  }
  quickActionsPopup.show(tr(STR_HOME_NEW_PAGE), labels.data(), count, 0, [this, templates](const int index) {
    pendingPageTemplate = templates[static_cast<size_t>(index)];
    pendingEditorPopup = EditorPopup::NamePage;
    requestUpdate();
  });
  requestUpdate();
}

// The keyboard, from the page's name or the new page's. A new page is added once named,
// after the one on screen, which it replaces there; one started empty opens in the
// editor. Back on the keyboard adds nothing.
void HomeActivity::openBookOrbitPageName(const bool renaming) {
  char name[BookOrbitHomePages::kNameSize];
  if (renaming) {
    bookOrbitUi->pageName(bookOrbitUi->pageOnScreen(), name, sizeof(name));
  } else {
    bookOrbitUi->newPageName(pendingPageTemplate, name, sizeof(name));
  }
  const BookOrbitHomePages::Template origin = pendingPageTemplate;
  startActivityForResult(std::make_unique<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_HOME_PAGE_NAME), name,
                                                                 BookOrbitHomePages::kNameSize - 1, InputType::Text),
                         [this, renaming, origin](const ActivityResult& result) {
                           if (result.isCancelled || !bookOrbitUi) return;
                           const std::string& text = std::get<KeyboardResult>(result.data).text;
                           bool added = false;
                           {
                             RenderLock lock;
                             if (renaming) {
                               bookOrbitUi->renamePage(text.c_str());
                             } else {
                               const int page = bookOrbitUi->addPage(origin, text.c_str());
                               added = page >= 0;
                               if (added) {
                                 reloadBookOrbitPages();
                                 bookOrbitUi->showPage(page);
                                 if (origin == BookOrbitHomePages::Template::Empty) bookOrbitUi->startEditing();
                               }
                             }
                           }
                           // A Library page lists the settings' shelves, which can be new to the snapshot.
                           if (added && !bookOrbitUi->editing() && syncNewBookOrbitShelves()) return;
                           requestUpdate();
                         });
}

// Asked first, Cancel selected: the page's widgets go with it.
void HomeActivity::openBookOrbitPageDeletion() {
  char name[BookOrbitHomePages::kNameSize];
  bookOrbitUi->pageName(bookOrbitUi->pageOnScreen(), name, sizeof(name));
  const std::array<const char*, 2> labels{tr(STR_HOME_DELETE_PAGE), tr(STR_CANCEL)};
  quickActionsPopup.show(name, labels.data(), static_cast<int>(labels.size()), 1, [this](const int index) {
    if (index == 0) {
      RenderLock lock;
      bookOrbitUi->deletePage();
      reloadBookOrbitPages();
    }
    requestUpdate();
  });
  requestUpdate();
}

// Asked first, Cancel selected: every page and layout goes. The Library page then lists
// the settings' shelves, which can be new to the snapshot.
void HomeActivity::openBookOrbitRestorePages() {
  const std::array<const char*, 2> labels{tr(STR_HOME_RESTORE_PAGES), tr(STR_CANCEL)};
  quickActionsPopup.show(tr(STR_HOME_RESTORE_PAGES_ASK), labels.data(), static_cast<int>(labels.size()), 1,
                         [this](const int index) {
                           if (index != 0) return requestUpdate();
                           {
                             RenderLock lock;
                             bookOrbitUi->restoreDefaults();
                             reloadBookOrbitPages();
                             bookOrbitUi->showPage(0);
                           }
                           if (syncNewBookOrbitShelves()) return;
                           requestUpdate();
                         });
  requestUpdate();
}

// The layouts drawn so far, then a new one while there is room.
void HomeActivity::openBookOrbitLayouts() {
  constexpr int kLayouts = BookOrbitHomePages::kMaxCustomLayouts;
  std::array<std::array<char, BookOrbitHomePages::kNameSize>, kLayouts> names{};
  std::array<int, kLayouts + 1> indices{};
  std::array<const char*, kLayouts + 1> labels{};
  int count = 0;
  for (int i = 0; i < kLayouts; i++) {
    if (!bookOrbitUi->customLayoutExists(i)) continue;
    bookOrbitUi->customLayoutName(i, names[static_cast<size_t>(count)].data(), names[0].size());
    indices[static_cast<size_t>(count)] = i;
    labels[static_cast<size_t>(count)] = names[static_cast<size_t>(count)].data();
    count++;
  }
  const int drawn = count;
  if (bookOrbitUi->canAddLayout()) {
    indices[static_cast<size_t>(count)] = -1;
    labels[static_cast<size_t>(count++)] = tr(STR_HOME_NEW_LAYOUT);
  }
  quickActionsPopup.show(tr(STR_HOME_LAYOUTS), labels.data(), count, 0, [this, indices, drawn](const int index) {
    const int layout = indices[static_cast<size_t>(index)];
    if (index < drawn) {
      pendingEditorLayout = layout;
      pendingEditorPopup = EditorPopup::LayoutActions;
      requestUpdate();
      return;
    }
    startBookOrbitDrawing(-1);
  });
  if (drawn > 0 && count > drawn) quickActionsPopup.setDividerAfterOption(drawn - 1);
  requestUpdate();
}

void HomeActivity::openBookOrbitLayoutActions(const int index) {
  char title[BookOrbitHomePages::kNameSize];
  bookOrbitUi->customLayoutName(index, title, sizeof(title));
  const std::array<const char*, 3> labels{tr(STR_HOME_EDIT_TILES), tr(STR_HOME_RENAME_LAYOUT),
                                          tr(STR_HOME_DELETE_LAYOUT)};
  quickActionsPopup.show(title, labels.data(), static_cast<int>(labels.size()), 0, [this, index](const int choice) {
    if (choice == 0) return startBookOrbitDrawing(index);
    if (choice == 1) {
      pendingEditorLayout = index;
      pendingEditorPopup = EditorPopup::LayoutName;
    } else if (bookOrbitUi->layoutInUse(index)) {
      LOG_INF("HOME", "Keeping custom layout %d: a page uses it", index + 1);
      pendingEditorPopup = EditorPopup::LayoutInUse;
    } else {
      RenderLock lock;
      bookOrbitUi->deleteLayout(index);
    }
    requestUpdate();
  });
  requestUpdate();
}

// The keyboard, from the layout's name; Back keeps it.
void HomeActivity::openBookOrbitLayoutName(const int index) {
  char name[BookOrbitHomePages::kNameSize];
  bookOrbitUi->customLayoutName(index, name, sizeof(name));
  startActivityForResult(std::make_unique<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_HOME_LAYOUT_NAME), name,
                                                                 BookOrbitHomePages::kNameSize - 1, InputType::Text),
                         [this, index](const ActivityResult& result) {
                           if (result.isCancelled || !bookOrbitUi) return;
                           const std::string& text = std::get<KeyboardResult>(result.data).text;
                           {
                             RenderLock lock;
                             bookOrbitUi->renameLayout(index, text.c_str());
                           }
                           requestUpdate();
                         });
}

void HomeActivity::startBookOrbitDrawing(const int index) {
  {
    RenderLock lock;
    if (!bookOrbitUi->startDrawing(index)) LOG_ERR("HOME", "Cannot draw custom layout %d", index + 1);
  }
  requestUpdate();
}

// The four buttons move over the cells; Confirm or a tap on a cell chooses the tile
// there, and Back or the footer's middle ends the drawing.
void HomeActivity::loopBookOrbitDrawing() {
  int tapped = -1;
  if (mappedInput.wasItemTapped(tapped)) {
    if (tapped == BookOrbitHomeUi::TAP_DONE) {
      finishBookOrbitDrawing();
    } else if (const auto* stop = bookOrbitUi->stopAt(tapped)) {
      openBookOrbitTileSizes(stop->arg);
    }
    return;
  }
  if (mappedInput.wasPressed(MappedInputManager::Button::Back)) backPressSeen = true;
  if (mappedInput.wasReleased(MappedInputManager::Button::Back) && backPressSeen) {
    finishBookOrbitDrawing();
    return;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    if (const auto* stop = bookOrbitUi->selectedStop()) openBookOrbitTileSizes(stop->arg);
    return;
  }
  const auto moveCell = [this](const int columns, const int rows) {
    {
      RenderLock lock;
      bookOrbitUi->moveCell(columns, rows);
    }
    requestUpdate();
  };
  buttonNavigator.onPressAndContinuous({MappedInputManager::Button::Left}, [&] { moveCell(-1, 0); });
  buttonNavigator.onPressAndContinuous({MappedInputManager::Button::Right}, [&] { moveCell(1, 0); });
  buttonNavigator.onPressAndContinuous({MappedInputManager::Button::Up}, [&] { moveCell(0, -1); });
  buttonNavigator.onPressAndContinuous({MappedInputManager::Button::Down}, [&] { moveCell(0, 1); });
}

// The sizes, the cell's tile's selected, then its removal.
void HomeActivity::openBookOrbitTileSizes(const int cell) {
  const BookOrbitHomePages::Slot tile = bookOrbitUi->cellTile(cell);
  std::array<std::array<char, 8>, kTileSizeCount> sizes{};
  std::array<const char*, kTileSizeCount + 1> labels{};
  int current = 0;
  for (int i = 0; i < kTileSizeCount; i++) {
    const TileSize& size = kTileSizes[i];
    BookOrbitHomeText::formatTileSize(size.columns, size.rows, sizes[static_cast<size_t>(i)].data(), sizes[0].size());
    labels[static_cast<size_t>(i)] = sizes[static_cast<size_t>(i)].data();
    if (size.columns == tile.columns && size.rows == tile.rows) current = i;
  }
  int count = kTileSizeCount;
  if (tile.columns > 0) labels[static_cast<size_t>(count++)] = tr(STR_HOME_REMOVE_TILE);
  quickActionsPopup.show(tr(STR_HOME_TILE_SIZE), labels.data(), count, current, [this, cell](const int index) {
    bool placed = true;
    {
      RenderLock lock;
      if (index < kTileSizeCount) {
        placed = bookOrbitUi->placeTile(cell, kTileSizes[index].columns, kTileSizes[index].rows);
      } else {
        bookOrbitUi->removeTile(cell);
      }
    }
    if (!placed) pendingEditorPopup = EditorPopup::TileLimit;
    requestUpdate();
  });
  if (count > kTileSizeCount) quickActionsPopup.setDividerAfterOption(kTileSizeCount - 1);
  requestUpdate();
}

// Saves a changed layout; the pages it lays out draw their covers at their new sizes.
void HomeActivity::finishBookOrbitDrawing() {
  {
    RenderLock lock;
    if (bookOrbitUi->finishDrawing()) reloadBookOrbitPages();
  }
  requestUpdate();
}

void HomeActivity::activateBookOrbitStop(const BookOrbitHomeUi::Stop& stop) {
  switch (stop.action) {
    case BookOrbitHomeUi::Action::OpenBook:
      if (stop.arg < recentBooks.size()) onSelectBook(recentBooks[stop.arg].path);
      break;
    case BookOrbitHomeUi::Action::OpenLibrary:
      onLibraryOpen();
      break;
    case BookOrbitHomeUi::Action::OpenStats:
      onReadingStatsOpen();
      break;
    case BookOrbitHomeUi::Action::OpenSavedItems:
      onSavedItemsOpen();
      break;
    case BookOrbitHomeUi::Action::OpenCatalogBook: {
      const BookOrbitHomeBook* book = bookOrbitUi->catalogBook(stop.arg);
      if (book == nullptr) break;
      std::string path;
      const bool onCard = BookOrbitDownloadIndex::lookup(book->id, path);
      if (onCard) {
        onSelectBook(path);
      } else {
        BookOrbitCatalogLink link;
        link.bookId = book->id;
        link.title = book->title;
        activityManager.goToBookOrbitCatalog(std::move(link));
      }
      break;
    }
    case BookOrbitHomeUi::Action::OpenCatalog:
      activityManager.goToBookOrbitCatalog();
      break;
    case BookOrbitHomeUi::Action::OpenAuthors:
    case BookOrbitHomeUi::Action::OpenSeries: {
      const bool authors = stop.action == BookOrbitHomeUi::Action::OpenAuthors;
      BookOrbitCatalogLink link;
      link.sectionId = authors ? "authors" : "series";
      link.title = authors ? tr(STR_HOME_AUTHORS) : tr(STR_HOME_SERIES);
      activityManager.goToBookOrbitCatalog(std::move(link));
      break;
    }
    case BookOrbitHomeUi::Action::OpenContinueReading: {
      BookOrbitCatalogLink link;
      link.sectionId = "continue-reading";
      link.title = tr(STR_CONTINUE_READING);
      activityManager.goToBookOrbitCatalog(std::move(link));
      break;
    }
    case BookOrbitHomeUi::Action::Refresh:
      // The whole sync, as BookOrbit Sync and the sleep sync: the open book, then the Home.
      silentRestartToNetwork(NetworkBootTarget::BOOKORBIT_HOME_REFRESH, BOOKORBIT_HOME_REFRESH_PAYLOAD_SYNC_BOOK);
      break;
    case BookOrbitHomeUi::Action::EditSlot:  // the editor's own
    case BookOrbitHomeUi::Action::None:
      break;
  }
}

void HomeActivity::loadBookOrbitThumbnails() {
  recentsLoading = true;
  bool showingLoading = false;
  Rect popupRect;
  const auto showLoadingProgress = [&](const int value) {
    if (!showingLoading) {
      showingLoading = true;
      popupRect = GUI.drawPopup(renderer, tr(STR_LOADING));
    }
    GUI.fillPopupProgress(renderer, popupRect, value);
    renderer.displayBuffer();
  };
  using CoverPlan = BookOrbitHomeStore::CoverPlan;
  // About 600 bytes, beside the EPUB loads below on the loop task's stack.
  const auto planned = makeUniqueNoThrow<CoverPlan>();
  if (!planned) {
    LOG_ERR("HOME", "Cannot allocate the cover plan (%u bytes)", static_cast<unsigned>(sizeof(CoverPlan)));
    recentsLoaded = true;
    recentsLoading = false;
    return;
  }
  bookOrbitUi->coverPlan(*planned);
  const CoverPlan& plan = *planned;
  const int count = std::min(static_cast<int>(recentBooks.size()), BookOrbitHomeUi::MAX_BOOKS);
  // The recent books a planned size draws: the first at the current book's sizes, the
  // others at the rows'. The shelves are the server's.
  const auto plannedBooks = [count](const CoverPlan::Size& size, int& first) {
    first = size.list == CoverPlan::List::CurrentBook ? 0 : 1;
    if (size.list != CoverPlan::List::CurrentBook && size.list != CoverPlan::List::Rows) return 0;
    return std::max(0, std::min(count, first + size.books) - first);
  };
  int total = 0;
  for (int s = 0; s < plan.count; s++) {
    int first = 0;
    total += plannedBooks(plan.sizes[static_cast<size_t>(s)], first);
  }
  int done = 0;
  for (int s = 0; s < plan.count; s++) {
    const CoverPlan::Size& size = plan.sizes[static_cast<size_t>(s)];
    int first = 0;
    const int books = plannedBooks(size, first);
    for (int i = first; i < first + books; i++, done++) {
      RecentBook& book = recentBooks[static_cast<size_t>(i)];
      if (book.coverState == RecentBook::CoverState::Missing || !Storage.exists(book.path.c_str())) continue;
      const std::string path = BookOrbitHomeUi::coverPath(book, size.width, size.height);
      if (path.empty() || Storage.exists(path.c_str())) continue;
      showLoadingProgress(100 * done / total);
      if (FsHelpers::hasEpubExtension(book.path)) {
        Epub epub(book.path, "/.crosspoint");
        if (!epub.load(true, true, Epub::XLocationLoadMode::Skip)) {
          LOG_ERR("HOME", "Cannot load EPUB cache for thumbnail: %s", book.path.c_str());
          continue;
        }
        if (!epub.generateAdaptiveThumbBmp(size.width, size.height, &renderer, SETTINGS.getReaderFontId()) &&
            !epub.hasCoverImage()) {
          markCoverMissing(book);
        }
      } else if (FsHelpers::hasXtcExtension(book.path)) {
        Xtc xtc(book.path, "/.crosspoint");
        if (xtc.load()) xtc.generateThumbBmp(static_cast<uint16_t>(size.width), static_cast<uint16_t>(size.height));
      }
    }
  }
  // Server covers at a size not decoded yet: a sync had no heap for them, or a page draws
  // them at a new size. Wi-Fi is off here, and nothing but a thumbnail generation
  // competes for the heap.
  if (BookOrbitHomeStore::hasPendingCovers(plan)) {
    showLoadingProgress(100);
    BookOrbitHomeStore::decodePendingCovers(nullptr, plan);
  }
  recentsLoaded = true;
  recentsLoading = false;
  // The popup is still in the framebuffer, and BookOrbitHomeUi repaints when it finds that.
  if (showingLoading) requestUpdate();
}

void HomeActivity::onExit() {
  Activity::onExit();

  coverGridUi.reset();
  bookOrbitUi.reset();
  carouselMenuTouchDownIndex = -1;
  freeCoverBuffer();
  gCarouselCache.invalidate();
  freeCarouselFrames();
  carouselWarmupPending = false;
}

bool HomeActivity::storeCoverBuffer() {
  // render() must have already set the cover rect; without it we'd be back to
  // cloning the whole framebuffer.
  if (coverRectW <= 0 || coverRectH <= 0) return false;
  freeCoverBuffer();
  const size_t needed = renderer.getRegionByteSize(coverRectX, coverRectY, coverRectW, coverRectH);
  if (needed == 0) return false;
  if (ESP.getFreeHeap() < needed || ESP.getMaxAllocHeap() < needed) {
    LOG_DBG("HOME", "Skipping cover buffer cache (%zu bytes, free=%u, maxAlloc=%u)", needed, ESP.getFreeHeap(),
            ESP.getMaxAllocHeap());
    return false;
  }
  coverBuffer = static_cast<uint8_t*>(malloc(needed));
  if (!coverBuffer) {
    LOG_ERR("HOME", "OOM: cover buffer (%u bytes)", (unsigned)needed);
    return false;
  }
  coverBufferSize = needed;
  if (!renderer.copyRegionToBuffer(coverRectX, coverRectY, coverRectW, coverRectH, coverBuffer, coverBufferSize)) {
    free(coverBuffer);
    coverBuffer = nullptr;
    coverBufferSize = 0;
    return false;
  }
  coverBufferInverted = SETTINGS.screenInverted != 0;
  return true;
}

bool HomeActivity::restoreCoverBuffer() {
  if (!coverBuffer || coverRectW <= 0 || coverRectH <= 0) return false;
  return renderer.copyBufferToRegion(coverRectX, coverRectY, coverRectW, coverRectH, coverBuffer, coverBufferSize);
}

void HomeActivity::freeCoverBuffer() {
  if (coverBuffer) {
    free(coverBuffer);
    coverBuffer = nullptr;
  }
  coverBufferSize = 0;
  coverBufferStored = false;
}

void HomeActivity::invalidateCoverCache() {
  coverRendered = false;
  freeCoverBuffer();
}

void HomeActivity::invalidatePolarityMismatchedCaches() {
  const bool darkModeEnabled = SETTINGS.screenInverted != 0;
  if (coverBufferStored && coverBufferInverted != darkModeEnabled) {
    invalidateCoverCache();
  }
  if (carouselFramesReady && carouselFramesInverted != darkModeEnabled) {
    freeCarouselFrames();
    gCarouselCache.invalidate();
    carouselWarmupPending = true;
  }
}

void HomeActivity::freeCarouselFrames() {
  // Instance pointers are aliases into the static cache — do not free here.
  for (int i = 0; i < kCarouselFrameCount; ++i) carouselFrames[i] = nullptr;
  carouselFramesReady = false;
}

bool HomeActivity::allocateCarouselFrameSlots(int targetFrameCount) {
  const size_t bufferSize = renderer.getBufferSize();
  const bool usePsram = psramHeapAvailable();
  int frameCount = 0;
  for (int attemptFrameCount = targetFrameCount; attemptFrameCount >= 1; --attemptFrameCount) {
    bool allocFailed = false;
    for (int i = 0; i < attemptFrameCount; ++i) {
      // This is a full framebuffer-sized cache, too large for stack/static
      // storage. PSRAM keeps the X4 Pro reader-exit path from fragmenting its
      // internal heap; C3 continues to use the guarded default heap path.
      auto frame = usePsram ? makePsramByteBufferNoThrow(bufferSize) : makeHeapByteBufferNoThrow(bufferSize);
      if (!frame) {
        LOG_ERR("HOME", "preRenderCarouselFrames: malloc failed for frame %d while allocating %d frame(s)", i,
                attemptFrameCount);
        allocFailed = true;
        break;
      }
      if (!usePsram && !hasHeapForCarouselFrameCache()) {
        LOG_INF("HOME", "carousel: low heap after frame cache alloc (%u free, %u maxAlloc); skipping cache",
                ESP.getFreeHeap(), ESP.getMaxAllocHeap());
        allocFailed = true;
        break;
      }
      gCarouselCache.frameStorage[i] = std::move(frame);
      gCarouselCache.frames[i] = gCarouselCache.frameStorage[i].get();
      gCarouselCache.frameBookIdx[i] = -1;
    }

    if (!allocFailed) {
      frameCount = attemptFrameCount;
      break;
    }

    for (int i = 0; i < attemptFrameCount; ++i) {
      gCarouselCache.frameStorage[i].reset();
      gCarouselCache.frames[i] = nullptr;
      gCarouselCache.frameBookIdx[i] = -1;
    }
  }

  if (frameCount == 0) {
    gCarouselCache.invalidate();
    return false;
  }

  gCarouselCache.frameCount = frameCount;
  LOG_INF("HOME", "carousel: frame cache capacity %d/%d (%s)", frameCount, targetFrameCount,
          usePsram ? "PSRAM" : "internal heap");
  return true;
}

void HomeActivity::renderCarouselFrameToCurrentBuffer(int bookIdx) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const auto safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  const int homeTop = metrics.homeTopPadding + UITheme::getHeaderRect(renderer, 0).y - metrics.topPadding;
  // Frame snapshots are independent of the live Home cover state in the members.
  bool frameCoverRendered = false, frameCoverStored = false, frameBufferRestored = false;
  LyraCarouselTheme::setPreRenderIndex(bookIdx);
  renderer.clearScreen();
  // Snapshot the expensive artwork only. Fresh progress/stats and controls are
  // added after restoring it, without rereading or repainting the covers.
  GUI.drawRecentBookCover(renderer, Rect{safe.x, homeTop, safe.width, metrics.homeCoverTileHeight}, recentBooks,
                          static_cast<int>(recentBooks.size()), frameCoverRendered, frameCoverStored,
                          frameBufferRestored, []() { return true; });
}

bool HomeActivity::saveCarouselFrameToDisk(uint64_t cacheKeyHash, int bookCount, int bookIdx, int slotIdx) {
  if (slotIdx < 0 || slotIdx >= kCarouselFrameCount || !carouselFrames[slotIdx] || bookIdx < 0 ||
      bookIdx >= bookCount) {
    return false;
  }
  const std::string cachePath = carouselCachePath(bookIdx);

  Storage.mkdir("/.crosspoint");
  if (Storage.exists(CAROUSEL_CACHE_TMP_PATH)) {
    Storage.remove(CAROUSEL_CACHE_TMP_PATH);
  }

  FsFile file;
  if (!Storage.openFileForWrite("HOME", CAROUSEL_CACHE_TMP_PATH, file)) {
    return false;
  }

  const CarouselCacheHeader header = {
      CAROUSEL_CACHE_MAGIC,
      CAROUSEL_CACHE_VERSION,
      static_cast<uint16_t>(bookCount),
      static_cast<uint32_t>(renderer.getBufferSize()),
      cacheKeyHash,
      static_cast<uint16_t>(renderer.getScreenWidth()),
      static_cast<uint16_t>(renderer.getScreenHeight()),
      static_cast<uint16_t>(LyraCarouselTheme::kCenterThumbW),
      static_cast<uint16_t>(LyraCarouselTheme::kCenterThumbH),
      static_cast<uint16_t>(LyraCarouselTheme::kSideCoverW),
      static_cast<uint16_t>(LyraCarouselTheme::kSideCoverH),
  };
  if (!serialization::tryWritePod(file, header)) {
    file.close();
    Storage.remove(CAROUSEL_CACHE_TMP_PATH);
    LOG_ERR("HOME", "carousel: failed to write SD cache header");
    return false;
  }

#if LOG_LEVEL >= 2
  const auto start = millis();
#endif
  // Save only the viewed position. Other positions are prepared when selected,
  // so entering Home never renders or writes the entire carousel in advance.
  const bool writeFailed = file.write(carouselFrames[slotIdx], renderer.getBufferSize()) != renderer.getBufferSize();

  const bool syncOk = file.sync();
  file.close();

  if (writeFailed || !syncOk) {
    Storage.remove(CAROUSEL_CACHE_TMP_PATH);
    LOG_ERR("HOME", "carousel: failed to write SD cache snapshot");
    return false;
  }

  if (Storage.exists(cachePath.c_str())) {
    Storage.remove(cachePath.c_str());
  }
  if (!Storage.rename(CAROUSEL_CACHE_TMP_PATH, cachePath.c_str())) {
    Storage.remove(CAROUSEL_CACHE_TMP_PATH);
    LOG_ERR("HOME", "carousel: failed to promote SD cache snapshot");
    return false;
  }

  if (Storage.exists(LEGACY_CAROUSEL_CACHE_PATH)) Storage.remove(LEGACY_CAROUSEL_CACHE_PATH);
  LOG_DBG("HOME", "carousel: saved SD artwork for book %d in %lums", bookIdx, millis() - start);
  return true;
}

bool HomeActivity::loadCarouselFrameFromDisk(uint64_t cacheKeyHash, int bookCount, int bookIdx, int slotIdx) {
  if (slotIdx < 0 || slotIdx >= kCarouselFrameCount || !gCarouselCache.frames[slotIdx] || bookIdx < 0 ||
      bookIdx >= bookCount) {
    return false;
  }

  FsFile file;
  if (!Storage.openFileForRead("HOME", carouselCachePath(bookIdx), file)) {
    return false;
  }

  CarouselCacheHeader header{};
  if (!readCarouselCacheHeader(file, header) ||
      !isCarouselCacheHeaderValid(header, cacheKeyHash, bookCount, renderer)) {
    file.close();
    return false;
  }

  const size_t expectedBytes = renderer.getBufferSize();
  size_t totalBytesRead = 0;
  while (totalBytesRead < expectedBytes) {
    const int bytesRead = file.read(gCarouselCache.frames[slotIdx] + totalBytesRead, expectedBytes - totalBytesRead);
    if (bytesRead <= 0) {
      break;
    }
    totalBytesRead += static_cast<size_t>(bytesRead);
  }
  file.close();
  if (totalBytesRead != expectedBytes) {
    LOG_ERR("HOME", "carousel: short read for slot %d (%zu/%zu bytes)", slotIdx, totalBytesRead, expectedBytes);
    return false;
  }

  gCarouselCache.frameBookIdx[slotIdx] = bookIdx;
  carouselFrames[slotIdx] = gCarouselCache.frames[slotIdx];
  return true;
}

int HomeActivity::chooseCarouselEvictionSlot(int centerIdx, int bookCount, std::optional<int> protectedBookIdx) {
  for (int i = 0; i < kCarouselFrameCount; ++i) {
    if (gCarouselCache.frames[i] && gCarouselCache.frameBookIdx[i] < 0) {
      return i;
    }
  }

  int evictSlot = -1;
  int maxDist = -1;
  for (int i = 0; i < kCarouselFrameCount; ++i) {
    if (!gCarouselCache.frames[i]) continue;
    const int cachedBookIdx = gCarouselCache.frameBookIdx[i];
    if (protectedBookIdx.has_value() && cachedBookIdx == protectedBookIdx.value()) continue;
    const int diff = std::abs(cachedBookIdx - centerIdx);
    const int dist = std::min(diff, bookCount - diff);
    if (dist > maxDist) {
      maxDist = dist;
      evictSlot = i;
    }
  }
  return evictSlot;
}

void HomeActivity::preRenderCarouselFrames() {
  const int bookCount = static_cast<int>(recentBooks.size());
  if (bookCount == 0) return;

  // Build cache key from book paths plus thumb-asset availability so we don't
  // reuse a stale snapshot built before carousel-sized thumbs existed.
  std::string newKey;
  uint64_t newKeyHash = 0;
  buildCarouselCacheKey(recentBooks, renderer, newKey, newKeyHash);

  // Cache hit: same books in same order — reuse without any SD reads
  if (newKey == gCarouselCache.key && gCarouselCache.frameCount > 0) {
    for (int i = 0; i < gCarouselCache.frameCount; ++i) carouselFrames[i] = gCarouselCache.frames[i];
    carouselFramesReady = true;
    carouselFramesInverted = SETTINGS.screenInverted != 0;
    coverRendered = false;
    coverBufferStored = false;
    return;
  }

  // Cache miss: free old cache and re-render
  if (!renderer.getFrameBuffer()) return;
  freeCoverBuffer();  // reclaim 48KB before allocating frames
  gCarouselCache.invalidate();

  if (!allocateCarouselFrameSlots(1)) return;

  const int initialBookIdx = getHighlightedBookIndex();
  const bool loaded = loadCarouselFrameFromDisk(newKeyHash, bookCount, initialBookIdx, 0);
  if (!loaded) renderCarouselFrame(initialBookIdx, 0);
  gCarouselCache.lastCenterIdx = initialBookIdx;
  gCarouselCache.key = newKey;
  gCarouselCache.keyHash = newKeyHash;
  carouselFramesReady = true;
  carouselFramesInverted = SETTINGS.screenInverted != 0;
  coverRendered = false;
  coverBufferStored = false;
  if (!loaded) saveCarouselFrameToDisk(newKeyHash, bookCount, initialBookIdx, 0);
}

bool HomeActivity::handleCoverLongPress() {
  int x = 0;
  int y = 0;
  if (minimalMenuOpen) {
    heldCoverIndex = -1;
    return false;
  }
  if (mappedInput.wasScreenTouchDown(x, y)) {
    heldCoverIndex = -1;
    mappedInput.wasCoverTouchedDown(heldCoverIndex);
    return false;
  }
  if (heldCoverIndex < 0) return false;
  if (!mappedInput.isScreenTouchHeld(x, y)) {
    heldCoverIndex = -1;
    return false;
  }
  if (!mappedInput.wasScreenLongPress(x, y)) return false;

  // Use the book from touch-down. Carousel can move the cover before the hold fires.
  const int bookIndex = std::exchange(heldCoverIndex, -1);
  mappedInput.suppressCurrentTouchContact();
  if (coverGridUi) {
    RenderLock lock(*this);
    coverGridUi->cancelTouch();
  }
  carouselCoverTouchDownIndex = -1;
  carouselCoverTouchDownWasSelected = false;
  carouselMenuTouchDownIndex = -1;
  showBookActionMenu(bookIndex);
  return true;
}

void HomeActivity::reloadAfterBookAction(const std::string& bookPath) {
  auto home =
      makeUniqueNoThrow<HomeActivity>(renderer, mappedInput, HomeMenuItem::NONE, HalDisplay::FAST_REFRESH, bookPath);
  if (!home) {
    LOG_ERR("HOME", "Cannot reload Home after book action");
    return;
  }
  activityManager.replaceActivity(std::move(home));
}

void HomeActivity::showBookActionMenu(const int index) {
  std::string path;
  std::string title;
  {
    RenderLock lock(*this);
    if (index < 0 || index >= getVisibleRecentBookCount()) return;
    path = recentBooks[index].path;
    title = recentBooks[index].title;
  }
  if (title.empty()) title = path.substr(path.find_last_of('/') + 1);

  auto menu = makeUniqueNoThrow<FileBrowserActionActivity>(renderer, mappedInput, title,
                                                           BookActions::buildFileActionItems(path));
  if (!menu) {
    LOG_ERR("HOME", "Cannot allocate book action menu");
    return;
  }
  startActivityForResult(std::move(menu), [this, path, title](const ActivityResult& result) {
    if (result.isCancelled) return;
    const auto* choice = std::get_if<FileBrowserActionResult>(&result.data);
    if (!choice) {
      LOG_ERR("HOME", "Book action result missing");
      return;
    }
    const auto action = static_cast<FileBrowserAction>(choice->action);
    if (BookActions::handleBookAction(*this, renderer, mappedInput, action, path, title,
                                      [this, path] { reloadAfterBookAction(path); })) {
      return;
    }
    switch (action) {
      case FileBrowserAction::Rename:
        BookActions::promptRenameFile(*this, renderer, mappedInput, path,
                                      [this](const std::string& newPath) { reloadAfterBookAction(newPath); });
        break;
      case FileBrowserAction::Delete: {
        auto confirm =
            makeUniqueNoThrow<ConfirmationActivity>(renderer, mappedInput, tr(STR_DELETE_ITEM_CONFIRM), title);
        if (!confirm) {
          LOG_ERR("HOME", "Cannot allocate book deletion confirmation");
          return;
        }
        startActivityForResult(std::move(confirm), [this, path](const ActivityResult& confirmation) {
          if (confirmation.isCancelled || !BookActions::deleteFile(path)) return;
          RECENT_BOOKS.removeByPath(path);
          reloadAfterBookAction({});
        });
        break;
      }
      case FileBrowserAction::SyncProgress: {
        PendingOverlayResume resume;
        resume.origin = PendingOverlayOrigin::Home;
        BookActions::syncProgress(renderer, mappedInput, path, std::move(resume));
        break;
      }
      case FileBrowserAction::SendNearby:
        activityManager.goToNearbyBookSend(path, false);
        break;
      case FileBrowserAction::ToggleCompleted: {
        bool completed = false;
        if (BookActions::toggleBookCompleted(path, title, completed)) {
          {
            RenderLock lock(*this);
            BookActions::drawToast(renderer, completed ? tr(STR_MARKED_FINISHED) : tr(STR_MARKED_UNFINISHED));
          }
          delay(1000);
          reloadAfterBookAction(path);
        }
        break;
      }
      default:
        break;
    }
  });
}

void HomeActivity::loop() {
  if (quickActionsLongPowerHandled) {
    if (!mappedInput.isPressed(MappedInputManager::Button::Power)) {
      quickActionsLongPowerHandled = false;
    }
    return;
  }

  if (SETTINGS.longPwrBtn == CrossPointSettings::SHORT_PWRBTN::QUICK_ACTIONS &&
      mappedInput.isPressed(MappedInputManager::Button::Power) &&
      mappedInput.getHeldTime() >= SETTINGS.getPowerButtonLongPressDuration()) {
    quickActionsLongPowerHandled = true;
    handleShortcutAction(CrossPointSettings::SHORT_PWRBTN::QUICK_ACTIONS);
    return;
  }

  if (quickActionsPopup.handleInput(mappedInput, [this] { requestUpdate(); })) {
    heldCoverIndex = -1;
    return;
  }
  if (handleCoverLongPress()) return;

  if (coverGridUi) {
    const int touched = coverGridUi->selectedAction(mappedInput);
    if (coverGridUi->app.invalidated()) requestUpdate();
    if (touched >= 0 && touched < getMenuItemCount()) {
      selectorIndex = touched;
      activateCoverGridSelection();
      return;
    }
    if (mappedInput.wasPressed(MappedInputManager::Button::Back)) backPressSeen = true;
    if (mappedInput.wasReleased(MappedInputManager::Button::Back) && backPressSeen && gridHasContinueReading) {
      openHomeBook(recentBooks.front().path);
      return;
    }
    if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
      activateCoverGridSelection();
      return;
    }

    const int bookCount = static_cast<int>(recentBooks.size());
    const int tabCount = CoverGridHomeUi::tabCount(hasPlugins, BOOKORBIT_STORE.hasCredentials());
    const auto cycleBand = [this](const int base, const int count, const int dir) {
      if (count <= 0) return;
      const int current = selectorIndex - base;
      selectorIndex =
          base + (current < 0 || current >= count ? (dir > 0 ? 0 : count - 1) : (current + count + dir) % count);
      requestUpdate();
    };
    buttonNavigator.onPressAndContinuous({MappedInputManager::Button::Up}, [&] { cycleBand(0, bookCount, -1); });
    buttonNavigator.onPressAndContinuous({MappedInputManager::Button::Down}, [&] { cycleBand(0, bookCount, 1); });
    buttonNavigator.onPressAndContinuous({MappedInputManager::Button::Left}, [this, &cycleBand, tabCount] {
      cycleBand(static_cast<int>(recentBooks.size()), tabCount, -1);
    });
    buttonNavigator.onPressAndContinuous({MappedInputManager::Button::Right}, [this, &cycleBand, tabCount] {
      cycleBand(static_cast<int>(recentBooks.size()), tabCount, 1);
    });
    return;
  }

  if (bookOrbitUi && !minimalMenuOpen) {
    loopBookOrbitHome();
    return;
  }

  if (usesMinimalHomeInteraction()) {
    const int pressedFrontButton = mappedInput.getPressedFrontButton();
    const int releasedFrontButton = mappedInput.getReleasedFrontButton();

    if (waitingForInitialFrontRelease()) return;

    if (homeBookSwapLongPressHandled) {
      if (releasedFrontButton == HalGPIO::BTN_BACK || !mappedInput.isFrontButtonPressed(HalGPIO::BTN_BACK)) {
        homeBookSwapLongPressHandled = false;
      }
      return;
    }

    if (minimalMenuOpen) {
      const auto menuItems = buildMinimalMenuItems(hasPlugins, hasReadingStats, hasBookmarks, hasClippings);
      const int menuCount = static_cast<int>(menuItems.size());
      if (menuCount <= 0) {
        minimalMenuOpen = false;
        minimalHomeNavIndex = -1;
        requestUpdate();
        return;
      }

      if (minimalMenuIndex >= menuCount) {
        minimalMenuIndex = menuCount - 1;
      }

      auto activateMinimalMenuAction = [this, &menuItems]() {
        lastMinimalMenuAction = menuItems[minimalMenuIndex].action;
        switch (menuItems[minimalMenuIndex].action) {
          case HomeMenuAction::BrowseFiles:
            onFileBrowserOpen();
            break;
          case HomeMenuAction::Library:
            onLibraryOpen();
            break;
          case HomeMenuAction::Plugins:
            onPluginsOpen();
            break;
          case HomeMenuAction::BookOrbitCatalog:
            activityManager.goToBookOrbitCatalog();
            break;
          case HomeMenuAction::ReadingStats:
            onReadingStatsOpen();
            break;
          case HomeMenuAction::Bookmarks:
            onSavedItemsOpen();
            break;
          case HomeMenuAction::FileTransfer:
            onFileTransferOpen();
            break;
          case HomeMenuAction::Settings:
            onSettingsOpen();
            break;
          case HomeMenuAction::CustomizeHome:
            openBookOrbitCustomize();
            break;
          case HomeMenuAction::ContinueReading:
            break;
        }
      };

      int touchedMenuIndex = -1;
      if (mappedInput.wasItemTouchedDown(touchedMenuIndex) && touchedMenuIndex >= 0 && touchedMenuIndex < menuCount) {
        if (minimalMenuIndex != touchedMenuIndex) {
          minimalMenuIndex = touchedMenuIndex;
          requestUpdate();
        }
        return;
      }
      if (mappedInput.wasItemTapped(touchedMenuIndex) && touchedMenuIndex >= 0 && touchedMenuIndex < menuCount) {
        minimalMenuIndex = touchedMenuIndex;
        activateMinimalMenuAction();
        return;
      }

      int touchX = 0;
      int touchY = 0;
      if (mappedInput.wasScreenTouchDown(touchX, touchY) &&
          !containsPoint(MinimalTheme::buttonMenuPanelRect(renderer, menuCount), touchX, touchY)) {
        minimalMenuOpen = false;
        minimalHomeNavIndex = -1;
        requestUpdate();
        return;
      }

      buttonNavigator.onPreviousPress([this, menuCount] {
        minimalMenuIndex = ButtonNavigator::previousIndex(minimalMenuIndex, menuCount);
        requestUpdate();
      });
      buttonNavigator.onNextPress([this, menuCount] {
        minimalMenuIndex = ButtonNavigator::nextIndex(minimalMenuIndex, menuCount);
        requestUpdate();
      });
      if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
        minimalMenuOpen = false;
        minimalHomeNavIndex = -1;
        requestUpdate();
        return;
      }
      if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
        activateMinimalMenuAction();
      }
      return;
    }

    switch (mappedInput.wasSwipe()) {
      case MappedInputManager::SwipeDir::Down:
        minimalHomeNavIndex = 2;
        onSettingsOpen();
        return;
      case MappedInputManager::SwipeDir::Right:
        minimalHomeNavIndex = 1;
        onMinimalBrowseOpen();
        return;
      case MappedInputManager::SwipeDir::Up:
        minimalHomeNavIndex = 0;
        openMinimalMenu();
        return;
      case MappedInputManager::SwipeDir::Left:
        if (mappedInput.hasTouch() && canSwapHomeBook()) {
          showNextRecentBookOnHome();
          return;
        }
        break;
      case MappedInputManager::SwipeDir::None:
        break;
    }

    if (canSwapHomeBook() && mappedInput.isFrontButtonPressed(HalGPIO::BTN_BACK) &&
        mappedInput.getHeldTime() >= HOME_BOOK_SWAP_LONG_PRESS_MS) {
      homeBookSwapLongPressHandled = true;
      showNextRecentBookOnHome();
      return;
    }

    const int homeNavCount = minimalHomeNavCount(!recentBooks.empty());
    if (minimalHomeNavIndex >= homeNavCount) {
      minimalHomeNavIndex = homeNavCount - 1;
    }

    // Touch readers do not show the front-button hints, so retain their
    // existing side-button handling without moving the non-touch hint focus.
    if (mappedInput.hasTouch()) {
      if (mappedInput.wasPressed(MappedInputManager::Button::Up)) {
        minimalHomeNavIndex = minimalHomeNavIndex < 0
                                  ? homeNavCount - 1
                                  : ButtonNavigator::previousIndex(minimalHomeNavIndex, homeNavCount);
        requestUpdate();
        return;
      }
      if (mappedInput.wasPressed(MappedInputManager::Button::Down)) {
        minimalHomeNavIndex =
            minimalHomeNavIndex < 0 ? 0 : ButtonNavigator::nextIndex(minimalHomeNavIndex, homeNavCount);
        requestUpdate();
        return;
      }
    }

    auto activateMinimalHomeNav = [this](int index) {
      switch (index) {
        case 0:
          openMinimalMenu();
          break;
        case 1:
          onMinimalBrowseOpen();
          break;
        case 2:
          onSettingsOpen();
          break;
        case 3:
          onContinueReading();
          break;
      }
    };

    int touchedHomeNav = -1;
    if (mappedInput.wasItemTouchedDown(touchedHomeNav) && touchedHomeNav >= 0 && touchedHomeNav < homeNavCount) {
      if (minimalHomeNavIndex != touchedHomeNav) {
        minimalHomeNavIndex = touchedHomeNav;
        requestUpdate();
      }
      return;
    }
    int touchedBookIndex = -1;
    if (mappedInput.wasCoverTouchedDown(touchedBookIndex) && touchedBookIndex >= 0 && !recentBooks.empty()) {
      if (minimalHomeNavIndex != 3) {
        minimalHomeNavIndex = 3;
        requestUpdate();
      }
      return;
    }
    if (mappedInput.wasItemTapped(touchedHomeNav) && touchedHomeNav >= 0 && touchedHomeNav < homeNavCount) {
      minimalHomeNavIndex = touchedHomeNav;
      activateMinimalHomeNav(minimalHomeNavIndex);
      return;
    }
    if (mappedInput.wasCoverTapped(touchedBookIndex) && touchedBookIndex >= 0 && !recentBooks.empty()) {
      minimalHomeNavIndex = 3;
      onContinueReading();
      return;
    }

    if (releasedFrontButton == HalGPIO::BTN_BACK) {
      minimalHomeNavIndex = 0;
      activateMinimalHomeNav(minimalHomeNavIndex);
      return;
    }
    if (releasedFrontButton == HalGPIO::BTN_CONFIRM) {
      minimalHomeNavIndex = 1;
      activateMinimalHomeNav(minimalHomeNavIndex);
      return;
    }
    if (releasedFrontButton == HalGPIO::BTN_LEFT) {
      minimalHomeNavIndex = 2;
      activateMinimalHomeNav(minimalHomeNavIndex);
      return;
    }
    if (releasedFrontButton == HalGPIO::BTN_RIGHT) {
      if (!recentBooks.empty()) {
        minimalHomeNavIndex = 3;
        activateMinimalHomeNav(minimalHomeNavIndex);
      }
      return;
    }
    if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
      onContinueReading();
      return;
    }
    return;
  }

  const bool isCarousel =
      static_cast<CrossPointSettings::UI_THEME>(SETTINGS.uiTheme) == CrossPointSettings::UI_THEME::LYRA_CAROUSEL;
  const bool carouselTouchOnly = isCarousel && mappedInput.hasTouchHardware();
  const int previousHighlightedBookIdx = getHighlightedBookIndex();
  const int visibleBookCount = getVisibleRecentBookCount();
  const int carouselMenuItemCount =
      isCarousel ? static_cast<int>(buildHomeMenuItems(hasPlugins, hasReadingStats, hasBookmarks, hasClippings).size())
                 : 0;

  MappedInputManager::SwipeDir carouselSwipe = MappedInputManager::SwipeDir::None;
  int carouselSwipeStartX = 0;
  int carouselSwipeStartY = 0;
  int carouselSwipeEndX = 0;
  int carouselSwipeEndY = 0;
  const bool hasCarouselSwipe =
      carouselTouchOnly && mappedInput.wasSwipeWithPoints(carouselSwipe, carouselSwipeStartX, carouselSwipeStartY,
                                                          carouselSwipeEndX, carouselSwipeEndY);
  const bool carouselSwipeStartsInMenu =
      hasCarouselSwipe && containsPoint(LyraCarouselTheme::buttonMenuTouchRect(renderer, carouselMenuItemCount),
                                        carouselSwipeStartX, carouselSwipeStartY);
  if (hasCarouselSwipe && carouselMenuTouchDownIndex >= 0) {
    carouselMenuTouchDownIndex = -1;
    requestUpdate();
  }

  // A touch swipe can also satisfy the generic Back gesture. Keep it in the
  // carousel path so a left-edge swipe cannot open the selected book instead.
  if (!hasCarouselSwipe && mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    backPressSeen = true;
  }

  // Minimal and Dashboard already returned through their dedicated home
  // interaction path above. On other themes, Back opens the most recent book.
  // Requiring a press observed on Home ignores the stale release that can
  // arrive after Back closed the previous activity.
  if (!carouselTouchOnly && !hasCarouselSwipe && mappedInput.wasReleased(MappedInputManager::Button::Back) &&
      backPressSeen && !recentBooks.empty()) {
    onContinueReading();
    return;
  }

  auto activateHomeMenuAction = [this](const HomeMenuAction action) {
    switch (action) {
      case HomeMenuAction::BrowseFiles:
        onFileBrowserOpen();
        break;
      case HomeMenuAction::ContinueReading:
        onContinueReading();
        break;
      case HomeMenuAction::Library:
        onLibraryOpen();
        break;
      case HomeMenuAction::Plugins:
        onPluginsOpen();
        break;
      case HomeMenuAction::BookOrbitCatalog:
        activityManager.goToBookOrbitCatalog();
        break;
      case HomeMenuAction::ReadingStats:
        onReadingStatsOpen();
        break;
      case HomeMenuAction::Bookmarks:
        onSavedItemsOpen();
        break;
      case HomeMenuAction::FileTransfer:
        onFileTransferOpen();
        break;
      case HomeMenuAction::Settings:
        onSettingsOpen();
        break;
      case HomeMenuAction::CustomizeHome:  // only in the BookOrbit theme's menu
        break;
    }
  };

  auto activateSelectedHomeItem = [this, visibleBookCount, &activateHomeMenuAction]() {
    const auto& metrics = UITheme::getInstance().getMetrics();
    if (!metrics.homeContinueReadingInMenu && selectorIndex < visibleBookCount) {
      openHomeBook(recentBooks[selectorIndex].path);
      return;
    }

    auto menuItems = buildSelectableHomeMenuItems(hasPlugins, hasReadingStats, hasBookmarks, hasClippings,
                                                  metrics.homeContinueReadingInMenu && !recentBooks.empty());
    const int menuSelectedIndex = selectorIndex - getHomeMenuSelectionOffset(recentBooks);
    if (menuSelectedIndex < 0 || menuSelectedIndex >= static_cast<int>(menuItems.size())) {
      return;
    }

    activateHomeMenuAction(menuItems[menuSelectedIndex].action);
  };

  if (homeBookSwapLongPressHandled) {
    if (!mappedInput.isPressed(MappedInputManager::Button::Confirm)) {
      homeBookSwapLongPressHandled = false;
    }
    return;
  }

  if (!isCarousel && canSwapHomeBook() && mappedInput.isPressed(MappedInputManager::Button::Confirm) &&
      mappedInput.getHeldTime() >= HOME_BOOK_SWAP_LONG_PRESS_MS) {
    homeBookSwapLongPressHandled = true;
    showNextRecentBookOnHome();
    return;
  }

  if (static_cast<CrossPointSettings::UI_THEME>(SETTINGS.uiTheme) == CrossPointSettings::UI_THEME::LYRA &&
      mappedInput.hasTouch() && canSwapHomeBook() && mappedInput.wasSwipe() == MappedInputManager::SwipeDir::Left) {
    showNextRecentBookOnHome();
    return;
  }

  if (isCarousel) {
    const int bookCount = visibleBookCount;
    const int menuItemCount = carouselMenuItemCount;
    bool inCarouselRow = (selectorIndex < bookCount);
    const int menuIdx = inCarouselRow ? 0 : (selectorIndex - bookCount);

    auto handleTouch = [&](const bool activate) {
      int touchedMenuIndex = -1;
      if (!activate && mappedInput.wasItemTouchedDown(touchedMenuIndex)) {
        if (touchedMenuIndex < 0 || touchedMenuIndex >= menuItemCount) return false;
        carouselMenuTouchDownIndex = touchedMenuIndex;
        requestUpdate();
        return true;
      }
      if (activate && mappedInput.wasItemTapped(touchedMenuIndex)) {
        if (touchedMenuIndex < 0 || touchedMenuIndex >= menuItemCount) return false;
        carouselMenuTouchDownIndex = -1;
        const auto menuItems = buildHomeMenuItems(hasPlugins, hasReadingStats, hasBookmarks, hasClippings);
        activateHomeMenuAction(menuItems[touchedMenuIndex].action);
        return true;
      }

      int bookIndex = -1;
      if (bookCount > 0 &&
          (activate ? mappedInput.wasCoverTapped(bookIndex) : mappedInput.wasCoverTouchedDown(bookIndex))) {
        bookIndex = std::clamp(bookIndex, 0, bookCount - 1);
        const int previousSelectorIndex = selectorIndex;
        const bool wasSelectedAtTouchStart = !activate && inCarouselRow && previousSelectorIndex == bookIndex;
        const bool shouldActivateBook =
            activate && ((carouselCoverTouchDownIndex == bookIndex && carouselCoverTouchDownWasSelected) ||
                         (carouselCoverTouchDownIndex < 0 && inCarouselRow && previousSelectorIndex == bookIndex));
        selectorIndex = bookIndex;
        lastCarouselBookIndex = bookIndex;
        if (!activate) {
          carouselCoverTouchDownIndex = bookIndex;
          carouselCoverTouchDownWasSelected = wasSelectedAtTouchStart;
        } else {
          carouselCoverTouchDownIndex = -1;
          carouselCoverTouchDownWasSelected = false;
        }
        if (selectorIndex != previousSelectorIndex) {
          invalidateCoverCache();
          // Touch-down returns early so the selected cover can repaint before
          // the finger lifts; keep the stats/context used by the next action
          // in sync with that new selection.
          updateHighlightedBookContext(false);
        }
        if (shouldActivateBook) {
          activateSelectedHomeItem();
        } else if (selectorIndex != previousSelectorIndex) {
          requestUpdate();
        }
        return true;
      }
      return false;
    };

    if (!hasCarouselSwipe && handleTouch(/*activate=*/false)) {
      return;
    }
    if (!hasCarouselSwipe && handleTouch(/*activate=*/true)) {
      return;
    }
    // A release outside the icon strip (including a cancelled tap) must clear
    // the transient touch highlight without changing carousel selection.
    if (!hasCarouselSwipe && carouselMenuTouchDownIndex >= 0 && mappedInput.wasScreenTouchReleased()) {
      carouselMenuTouchDownIndex = -1;
      requestUpdate();
      return;
    }

    auto moveRight = [&]() {
      if (inCarouselRow && bookCount > 0) {
        selectorIndex = (selectorIndex + 1) % bookCount;
        lastCarouselBookIndex = selectorIndex;
      } else if (!inCarouselRow) {
        selectorIndex = bookCount + (menuIdx + 1) % menuItemCount;
      }
      requestUpdate();
    };
    auto moveLeft = [&]() {
      if (inCarouselRow && bookCount > 0) {
        selectorIndex = (selectorIndex + bookCount - 1) % bookCount;
        lastCarouselBookIndex = selectorIndex;
      } else if (!inCarouselRow) {
        selectorIndex = bookCount + (menuIdx + menuItemCount - 1) % menuItemCount;
      }
      requestUpdate();
    };

    bool handledHorizontalNav = false;
    if (hasCarouselSwipe) {
      // A swipe that starts in the icon strip is consumed. It must not select
      // an icon or turn into carousel navigation as it passes through one.
      if (carouselSwipeStartsInMenu) return;

      switch (carouselSwipe) {
        case MappedInputManager::SwipeDir::Left:
        case MappedInputManager::SwipeDir::Right:
          if (bookCount <= 0) return;
          if (!inCarouselRow) {
            selectorIndex = std::clamp(lastCarouselBookIndex, 0, bookCount - 1);
            lastCarouselBookIndex = selectorIndex;
            inCarouselRow = true;
            invalidateCoverCache();
          }
          if (carouselSwipe == MappedInputManager::SwipeDir::Left) {
            moveRight();
          } else {
            moveLeft();
          }
          handledHorizontalNav = true;
          break;
        case MappedInputManager::SwipeDir::None:
        case MappedInputManager::SwipeDir::Up:
        case MappedInputManager::SwipeDir::Down:
          break;
      }
    }

    if (!carouselTouchOnly) {
      if (!handledHorizontalNav && mappedInput.wasPressed(MappedInputManager::Button::Right)) {
        moveRight();
      }
      if (!handledHorizontalNav && mappedInput.wasPressed(MappedInputManager::Button::Left)) {
        moveLeft();
      }
      if (mappedInput.wasPressed(MappedInputManager::Button::Down)) {
        if (inCarouselRow) {
          lastCarouselBookIndex = selectorIndex;
          selectorIndex = bookCount;
          invalidateCoverCache();
        } else {
          selectorIndex = lastCarouselBookIndex;
          invalidateCoverCache();
        }
        requestUpdate();
      }
      if (mappedInput.wasPressed(MappedInputManager::Button::Up)) {
        if (inCarouselRow) {
          lastCarouselBookIndex = selectorIndex;
          selectorIndex = bookCount;
          invalidateCoverCache();
        } else {
          selectorIndex = lastCarouselBookIndex;
          invalidateCoverCache();
        }
        requestUpdate();
      }
    }
  } else {
    const auto& metrics = UITheme::getInstance().getMetrics();
    const auto menuItems = buildSelectableHomeMenuItems(hasPlugins, hasReadingStats, hasBookmarks, hasClippings,
                                                        metrics.homeContinueReadingInMenu && !recentBooks.empty());
    auto handleTouch = [&](const bool activate) {
      int touchedBookIndex = -1;
      if (activate ? mappedInput.wasCoverTapped(touchedBookIndex) : mappedInput.wasCoverTouchedDown(touchedBookIndex)) {
        if (touchedBookIndex < 0 || touchedBookIndex >= visibleBookCount) return false;
        const int previousSelectorIndex = selectorIndex;
        selectorIndex = metrics.homeContinueReadingInMenu ? 0 : touchedBookIndex;
        if (activate) {
          activateSelectedHomeItem();
        } else if (selectorIndex != previousSelectorIndex) {
          requestUpdate();
        }
        return true;
      }

      int touchedMenuIndex = -1;
      if (activate ? mappedInput.wasItemTapped(touchedMenuIndex) : mappedInput.wasItemTouchedDown(touchedMenuIndex)) {
        if (touchedMenuIndex < 0 || touchedMenuIndex >= static_cast<int>(menuItems.size())) return false;
        const int previousSelectorIndex = selectorIndex;
        selectorIndex = getHomeMenuSelectionOffset(recentBooks) + touchedMenuIndex;
        if (activate) {
          activateSelectedHomeItem();
        } else if (selectorIndex != previousSelectorIndex) {
          requestUpdate();
        }
        return true;
      }
      return false;
    };

    if (handleTouch(/*activate=*/false)) {
      return;
    }
    if (handleTouch(/*activate=*/true)) {
      return;
    }

    // Lyra and Lyra Extended show seven menu rows per page and turn pages by moving the
    // selection past the last row -- a button motion. On touch boards a vertical swipe that
    // starts in the menu turns the page instead, so the entries beyond the first page
    // (Settings, last of nine) stay within reach. The swipe is clamped, not wrapped: reaching
    // the end of a list should feel like the end, not a jump back to the top.
    const auto uiTheme = static_cast<CrossPointSettings::UI_THEME>(SETTINGS.uiTheme);
    const bool pagedLyraMenu =
        uiTheme == CrossPointSettings::UI_THEME::LYRA || uiTheme == CrossPointSettings::UI_THEME::LYRA_3_COVERS;
    if (pagedLyraMenu && mappedInput.hasTouch()) {
      MappedInputManager::SwipeDir swipe = MappedInputManager::SwipeDir::None;
      int startX = 0;
      int startY = 0;
      int endX = 0;
      int endY = 0;
      const int menuTop = metrics.homeTopPadding + metrics.homeCoverTileHeight + metrics.homeMenuTopOffset;
      if (mappedInput.wasSwipeWithPoints(swipe, startX, startY, endX, endY) && startY >= menuTop &&
          (swipe == MappedInputManager::SwipeDir::Up || swipe == MappedInputManager::SwipeDir::Down)) {
        const int itemCount = static_cast<int>(menuItems.size());
        // The page size the last render drew, which a short screen makes smaller than seven.
        const int drawnPageItems = lyraMenuPageItems.load(std::memory_order_relaxed);
        const int pageItems = drawnPageItems > 0 ? drawnPageItems : LyraTheme::kMenuPageItems;
        if (itemCount > pageItems) {
          const int menuOffset = getHomeMenuSelectionOffset(recentBooks);
          const int page = std::max(0, selectorIndex - menuOffset) / pageItems;
          const int lastPage = (itemCount - 1) / pageItems;
          const int nextPage =
              swipe == MappedInputManager::SwipeDir::Up ? std::min(page + 1, lastPage) : std::max(page - 1, 0);
          if (nextPage != page) {
            selectorIndex = menuOffset + nextPage * pageItems;
            requestUpdate();
          }
        }
        return;
      }
    }

    const int menuCount = getMenuItemCount();
    buttonNavigator.onNext([this, menuCount] {
      selectorIndex = ButtonNavigator::nextIndex(selectorIndex, menuCount);
      requestUpdate();
    });
    buttonNavigator.onPrevious([this, menuCount] {
      selectorIndex = ButtonNavigator::previousIndex(selectorIndex, menuCount);
      requestUpdate();
    });
  }

  if (getHighlightedBookIndex() != previousHighlightedBookIdx) {
    updateHighlightedBookContext();
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm) && !(isCarousel && mappedInput.hasTouchHardware())) {
    activateSelectedHomeItem();
  }
}

void HomeActivity::activateCoverGridSelection() {
  if (selectorIndex < 0) return;
  if (selectorIndex < static_cast<int>(recentBooks.size())) {
    openHomeBook(recentBooks[selectorIndex].path);
    return;
  }
  const int tab = selectorIndex - static_cast<int>(recentBooks.size());
  switch (CoverGridHomeUi::tabAt(tab, hasPlugins, BOOKORBIT_STORE.hasCredentials())) {
    case CoverGridHomeUi::Tab::Files:
      onFileBrowserOpen();
      break;
    case CoverGridHomeUi::Tab::Library:
      onLibraryOpen();
      break;
    case CoverGridHomeUi::Tab::Plugins:
      onPluginsOpen();
      break;
    case CoverGridHomeUi::Tab::BookOrbit:
      activityManager.goToBookOrbitCatalog();
      break;
    case CoverGridHomeUi::Tab::Transfer:
      onFileTransferOpen();
      break;
    case CoverGridHomeUi::Tab::Settings:
      onSettingsOpen();
      break;
    case CoverGridHomeUi::Tab::Count:
      break;
  }
}

bool HomeActivity::handleShortcutAction(const CrossPointSettings::SHORT_PWRBTN action) {
  if (action == CrossPointSettings::SHORT_PWRBTN::FILE_BROWSER) {
    onFileBrowserOpen();
    return true;
  }

  if (action != CrossPointSettings::SHORT_PWRBTN::QUICK_ACTIONS) {
    return false;
  }

  if (quickActionsLongPowerHandled && mappedInput.wasReleased(MappedInputManager::Button::Power)) {
    quickActionsLongPowerHandled = false;
    return true;
  }

  QuickActions::showConfiguredPopup(
      quickActionsPopup, [this] { requestUpdate(); },
      [this](const auto selectedAction) {
        if (selectedAction == CrossPointSettings::SHORT_PWRBTN::FORCE_REFRESH) {
          // OptionPopup has already dismissed itself. Repaint Home before flushing
          // so the full refresh cannot preserve the popup in the panel image.
          initialRefreshMode = HalDisplay::FULL_REFRESH;
          requestUpdate();
          return;
        }
        dispatchShortcutAction(selectedAction);
      },
      [](const auto selectedAction) {
        return isPowerButtonActionAvailableOutsideReader(selectedAction) ||
               selectedAction == CrossPointSettings::SHORT_PWRBTN::FILE_BROWSER;
      });
  return true;
}

void HomeActivity::render(RenderLock&&) {
  if (quickActionsPopup.processRender(renderer, mappedInput)) {
    return;
  }

  invalidatePolarityMismatchedCaches();

  const auto& metrics = UITheme::getInstance().getMetrics();
  const auto safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  const int homeTop = metrics.homeTopPadding + UITheme::getHeaderRect(renderer, 0).y - metrics.topPadding;
  const auto displayHomeBuffer = [this] {
    renderer.displayBuffer(initialRefreshMode);
    initialRefreshMode = HalDisplay::FAST_REFRESH;
  };

  if (coverGridUi) {
    renderer.clearScreen();
    coverGridUi->setSelection(selectorIndex);
    coverGridUi->render();
    const auto labels = mappedInput.mapLabels(gridHasContinueReading ? tr(STR_READ) : "", tr(STR_SELECT),
                                              tr(STR_DIR_LEFT), tr(STR_DIR_RIGHT));
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    displayHomeBuffer();

    // Layout records each slot's thumbnail size, and its cover path, before
    // painting it. New sizes only mean the thumbnails must be checked.
    if (coverGridUi->takeThumbHeightsChanged()) recentsLoaded = false;
    // The panel already shows Home; repaint only for new artwork or to clear
    // the progress popup, rather than repeating an identical frame.
    if (!recentsLoaded && !recentsLoading && loadCoverGridThumbnails()) {
      coverGridUi->refreshCoverPaths();
      requestUpdate();
    }
    return;
  }

  if (bookOrbitUi && !minimalMenuOpen) {
    bookOrbitUi->render(initialRefreshMode);
    initialRefreshMode = HalDisplay::FAST_REFRESH;
    firstRenderDone = true;
    if (!recentsLoaded && !recentsLoading) loadBookOrbitThumbnails();
    return;
  }

  if (usesMinimalHomeInteraction()) {
    renderer.clearScreen();

    if (minimalMenuOpen) {
      GUI.drawHeader(renderer, UITheme::getHeaderRect(renderer, metrics.homeTopPadding), nullptr);
      const auto menuItems = buildMinimalMenuItems(hasPlugins, hasReadingStats, hasBookmarks, hasClippings);
      GUI.drawButtonMenu(
          renderer, Rect{safe.x, homeTop, safe.width, std::max(0, safe.y + safe.height - homeTop)},
          static_cast<int>(menuItems.size()), minimalMenuIndex,
          [&menuItems](int index) { return menuItems[index].label; },
          [&menuItems](int index) { return menuItems[index].icon; });
      if (showMinimalHomeButtonHints(mappedInput)) {
        const auto labels = mappedInput.mapLabels(mappedInput.withBackArrow(tr(STR_BACK)), tr(STR_SELECT),
                                                  tr(STR_DIR_UP), tr(STR_DIR_DOWN));
        GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
      }
      displayHomeBuffer();
      return;
    }

    bool bufferRestored = coverBufferStored && restoreCoverBuffer();
    GUI.drawHeader(renderer, UITheme::getHeaderRect(renderer, metrics.homeTopPadding), nullptr);

    coverRectX = safe.x;
    coverRectY = homeTop;
    coverRectW = safe.width;
    coverRectH = metrics.homeCoverTileHeight;

    GUI.drawRecentBookCover(renderer, Rect{safe.x, homeTop, safe.width, metrics.homeCoverTileHeight}, recentBooks,
                            selectorIndex, coverRendered, coverBufferStored, bufferRestored,
                            std::bind(&HomeActivity::storeCoverBuffer, this),
                            (isDashboardTheme() || hasAnyBookStats(currentBookStats)) ? &currentBookStats : nullptr,
                            currentBookProgressPercent, &globalStats, currentBookChapterTitle.c_str());

    const int homeNavCount = minimalHomeNavCount(!recentBooks.empty());
    if (minimalHomeNavIndex >= homeNavCount) {
      minimalHomeNavIndex = homeNavCount - 1;
    }
    if (showMinimalHomeButtonHints(mappedInput)) {
      MinimalTheme::setHomeButtonHintSelection(minimalHomeNavIndex);
      GUI.drawButtonHints(renderer, tr(STR_MENU),
                          SETTINGS.isLibraryFileBrowserSwapped() ? tr(STR_LIBRARY) : tr(STR_BROWSE),
                          tr(STR_SETTINGS_SHORT), recentBooks.empty() ? "" : tr(STR_READ));
    }

    displayHomeBuffer();

    if (!recentsLoaded && !recentsLoading) {
      recentsLoading = true;
      loadRecentCovers(metrics.homeCoverHeight);
    }
    return;
  }

  // Fast path: restore artwork and draw current progress and controls.
  if (carouselFramesReady) {
    uint8_t* frameBuffer = renderer.getFrameBuffer();
    const int bookCount = static_cast<int>(recentBooks.size());
    const bool inCarouselRow = (selectorIndex < bookCount);
    const int centerIdx = inCarouselRow ? selectorIndex : lastCarouselBookIndex;
    int slotIdx = gCarouselCache.findFrameSlot(centerIdx);
    bool saveViewedFrame = false;

    if (frameBuffer && slotIdx < 0 && gCarouselCache.keyHash != 0 && bookCount > 0) {
      const int evictSlot = chooseCarouselEvictionSlot(centerIdx, bookCount);
      if (evictSlot >= 0) {
        if (!loadCarouselFrameFromDisk(gCarouselCache.keyHash, bookCount, centerIdx, evictSlot)) {
          renderCarouselFrame(centerIdx, evictSlot);
          saveViewedFrame = true;
        }
        slotIdx = evictSlot;
      }
    }

    if (frameBuffer && slotIdx >= 0 && carouselFrames[slotIdx]) {
      memcpy(frameBuffer, carouselFrames[slotIdx], renderer.getBufferSize());
      LyraCarouselTheme::setPreRenderIndex(centerIdx);

      // The snapshot contains artwork only; all changing UI uses current state.
      const Rect coverRect{safe.x, homeTop, safe.width, metrics.homeCoverTileHeight};
      const auto& carouselTheme = static_cast<const LyraCarouselTheme&>(GUI);
      GUI.drawHeader(renderer, UITheme::getHeaderRect(renderer, metrics.homeTopPadding), nullptr);
      GUI.drawCarouselBorder(renderer, coverRect, recentBooks, centerIdx, inCarouselRow);
      carouselTheme.drawReadingProgress(renderer, coverRect, recentBooks,
                                        hasAnyBookStats(currentBookStats) ? &currentBookStats : nullptr,
                                        currentBookProgressPercent);
      const auto menuItems = buildHomeMenuItems(hasPlugins, hasReadingStats, hasBookmarks, hasClippings);
      const int menuHighlightIndex = mappedInput.hasTouchHardware()
                                         ? carouselMenuTouchDownIndex
                                         : (inCarouselRow ? -1 : selectorIndex - static_cast<int>(recentBooks.size()));
      GUI.drawButtonMenu(
          renderer, Rect{}, static_cast<int>(menuItems.size()), menuHighlightIndex,
          [&menuItems](int index) { return menuItems[index].label; },
          [&menuItems](int index) { return menuItems[index].icon; });
      const auto labels = mappedInput.mapLabels(tr(STR_READ), tr(STR_SELECT), tr(STR_DIR_LEFT), tr(STR_DIR_RIGHT));
      GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);

      displayHomeBuffer();
      if (saveViewedFrame) saveCarouselFrameToDisk(gCarouselCache.keyHash, bookCount, centerIdx, slotIdx);
      // Mirror the slow path: Home is already on the panel before SD work starts.
      if (!recentsLoaded && !recentsLoading) {
        recentsLoading = true;
        loadRecentCovers(metrics.homeCoverHeight);
      }
      return;
    }
  }

  renderer.clearScreen();
  bool bufferRestored = coverBufferStored && restoreCoverBuffer();

  auto menuItems = buildSelectableHomeMenuItems(hasPlugins, hasReadingStats, hasBookmarks, hasClippings,
                                                metrics.homeContinueReadingInMenu && !recentBooks.empty());
  int homeCoverTileHeight = metrics.homeCoverTileHeight;
  if (SETTINGS.uiTheme == CrossPointSettings::UI_THEME::CLASSIC) {
    // Keep the four always-present actions clear of the button-hint strip on
    // shorter displays; any optional actions paginate below them.
    const int menuRows = std::min(4, static_cast<int>(menuItems.size()));
    const int requiredMenuHeight =
        metrics.verticalSpacing + menuRows * metrics.menuRowHeight + std::max(0, menuRows - 1) * metrics.menuSpacing;
    const int maxCoverHeight = safe.y + safe.height - homeTop - metrics.homeMenuTopOffset - requiredMenuHeight;
    homeCoverTileHeight = std::clamp(maxCoverHeight, 0, metrics.homeCoverTileHeight);
  }

  GUI.drawHeader(renderer, UITheme::getHeaderRect(renderer, metrics.homeTopPadding),
                 metrics.homeContinueReadingInMenu && !recentBooks.empty() ? recentBooks[0].title.c_str() : nullptr,
                 nullptr, false, true, true);

  // Record the tile rect so storeCoverBuffer (called from the theme) knows
  // which sub-region of the framebuffer to snapshot. ~16 KB in Portrait
  // instead of the 48 KB full framebuffer the previous bind captured.
  coverRectX = safe.x;
  coverRectY = homeTop;
  coverRectW = safe.width;
  coverRectH = homeCoverTileHeight;

  GUI.drawRecentBookCover(renderer, Rect{safe.x, homeTop, safe.width, homeCoverTileHeight}, recentBooks, selectorIndex,
                          coverRendered, coverBufferStored, bufferRestored,
                          std::bind(&HomeActivity::storeCoverBuffer, this),
                          hasAnyBookStats(currentBookStats) ? &currentBookStats : nullptr, currentBookProgressPercent);

  const int menuStartY = homeTop + homeCoverTileHeight + metrics.homeMenuTopOffset;
  const int menuEndY = safe.y + safe.height;
  const int menuHeight = std::max(0, menuEndY - menuStartY);

  const bool isCarouselTheme =
      static_cast<CrossPointSettings::UI_THEME>(SETTINGS.uiTheme) == CrossPointSettings::UI_THEME::LYRA_CAROUSEL;
  const int menuSelectedIndex = isCarouselTheme && mappedInput.hasTouchHardware()
                                    ? carouselMenuTouchDownIndex
                                    : selectorIndex - getHomeMenuSelectionOffset(recentBooks);
  lyraMenuPageItems.store(LyraTheme::menuPageItems(Rect{safe.x, menuStartY, safe.width, menuHeight}),
                          std::memory_order_relaxed);
  GUI.drawButtonMenu(
      renderer, Rect{safe.x, menuStartY, safe.width, menuHeight}, static_cast<int>(menuItems.size()), menuSelectedIndex,
      [&menuItems](int index) { return menuItems[index].label; },
      [&menuItems](int index) { return menuItems[index].icon; });

  const char* readLabel = recentBooks.empty() ? "" : tr(STR_READ);
  const auto labels = isCarouselTheme
                          ? mappedInput.mapLabels(readLabel, tr(STR_SELECT), tr(STR_DIR_LEFT), tr(STR_DIR_RIGHT))
                          : mappedInput.mapLabels(readLabel, tr(STR_SELECT), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);

  displayHomeBuffer();

  // The panel already shows Home, so missing-thumbnail work can start now.
  // loadRecentCovers() requests its own repaint only when artwork changes;
  // repainting the identical first frame cost a full panel refresh.
  if (!recentsLoaded && !recentsLoading) {
    recentsLoading = true;
    loadRecentCovers(metrics.homeCoverHeight);
  }

  if (carouselWarmupPending && !carouselFramesReady) {
    // Resolve any missing cover thumbs first, then warm the carousel snapshot.
    // Cover generation needs more contiguous heap than the frame cache path.
    carouselWarmupPending = false;
    preRenderCarouselFrames();
    if (carouselFramesReady) {
      requestUpdate();
    }
  }
}

void HomeActivity::renderCarouselFrame(int bookIdx, int slotIdx) {
  if (slotIdx < 0 || slotIdx >= kCarouselFrameCount) {
    LOG_ERR("HOME", "carousel: invalid frame slot %d", slotIdx);
    return;
  }
  const uint8_t* frameBuffer = renderer.getFrameBuffer();
  if (!frameBuffer || !gCarouselCache.frames[slotIdx]) return;
  renderCarouselFrameToCurrentBuffer(bookIdx);

  memcpy(gCarouselCache.frames[slotIdx], frameBuffer, renderer.getBufferSize());
  gCarouselCache.frameBookIdx[slotIdx] = bookIdx;
  carouselFrames[slotIdx] = gCarouselCache.frames[slotIdx];
}

void HomeActivity::openHomeBook(const std::string& path) {
  // renderCarouselFrame() uses the same static cache on the render task. Hold
  // its lock while invalidating so a book selection cannot free a destination
  // buffer midway through the snapshot copy.
  {
    RenderLock lock;
    gCarouselCache.invalidate();
    freeCarouselFrames();
  }
  if (Storage.exists(CAROUSEL_CACHE_TMP_PATH)) {
    Storage.remove(CAROUSEL_CACHE_TMP_PATH);
  }
  activityManager.goToSelectedBook(path);
}

void HomeActivity::onMinimalBrowseOpen() {
  if (SETTINGS.isLibraryFileBrowserSwapped()) {
    onLibraryOpen();
  } else {
    onFileBrowserOpen();
  }
}

void HomeActivity::onFileBrowserOpen() { activityManager.goToFileBrowser(); }

void HomeActivity::onContinueReading() {
  if (recentBooks.empty()) return;

  const bool isCarousel =
      static_cast<CrossPointSettings::UI_THEME>(SETTINGS.uiTheme) == CrossPointSettings::UI_THEME::LYRA_CAROUSEL;
  const int bookIndex = isCarousel ? getHighlightedBookIndex() : 0;
  if (bookIndex >= 0 && bookIndex < static_cast<int>(recentBooks.size())) {
    openHomeBook(recentBooks[bookIndex].path);
  }
}

void HomeActivity::onLibraryOpen() { activityManager.goToLibrary(); }

void HomeActivity::onSettingsOpen() { activityManager.goToSettings(); }

void HomeActivity::onFileTransferOpen() { activityManager.goToFileTransfer(); }

void HomeActivity::onPluginsOpen() { activityManager.goToPlugins(); }

void HomeActivity::onReadingStatsOpen() {
  if (!SETTINGS.shouldTrackReadingStats()) return;
  const int highlightedBookIdx = getHighlightedBookIndex();
  std::string bookTitle =
      highlightedBookIdx >= 0 ? recentBooks[highlightedBookIdx].title : std::string(tr(STR_READING_STATS));
  const bool hasBookStats =
      highlightedBookIdx >= 0 && (FsHelpers::hasEpubExtension(recentBooks[highlightedBookIdx].path) ||
                                  FsHelpers::hasXtcExtension(recentBooks[highlightedBookIdx].path));
  std::string cachePath = hasBookStats ? RecentBookData::cachePath(recentBooks[highlightedBookIdx]) : std::string{};
  const bool showBookStats = !cachePath.empty() && BookStatsTracking::isBookEnabled(cachePath);
  if (!showBookStats) {
    cachePath.clear();
    bookTitle = tr(STR_READING_STATS);
  }
  const BookReadingStats displayBookStats = showBookStats ? currentBookStats : BookReadingStats{};
  const float progress = showBookStats ? currentBookProgressPercent : -1.0f;
  const std::string syncBookPath = showBookStats ? recentBooks[highlightedBookIdx].path : std::string{};
  if (showAllDevicesStats) {
    auto stats = std::make_unique<BookStatsActivity>(renderer, mappedInput, bookTitle, cachePath, displayBookStats,
                                                     progress, false, 0, globalStats, allDevicesGlobalStats, true);
    stats->setSyncBookPath(syncBookPath);
    startActivityForResult(std::move(stats), [this](const ActivityResult& result) {
      mappedInput.suppressNextConfirmRelease();
      const auto* statsResult = std::get_if<ReadingStatsResult>(&result.data);
      if (statsResult && statsResult->changed) {
        globalStats = GlobalReadingStats::load();
        showAllDevicesStats = GlobalReadingStats::hasSyncedStats();
        allDevicesGlobalStats = showAllDevicesStats ? GlobalReadingStats::loadAggregated(globalStats) : globalStats;
        bookStatsCached = false;
        updateHighlightedBookContext();
      }
      requestUpdate();
    });
  } else {
    auto stats = std::make_unique<BookStatsActivity>(renderer, mappedInput, bookTitle, cachePath, displayBookStats,
                                                     progress, false, 0, globalStats, true);
    stats->setSyncBookPath(syncBookPath);
    startActivityForResult(std::move(stats), [this](const ActivityResult& result) {
      mappedInput.suppressNextConfirmRelease();
      const auto* statsResult = std::get_if<ReadingStatsResult>(&result.data);
      if (statsResult && statsResult->changed) {
        globalStats = GlobalReadingStats::load();
        showAllDevicesStats = GlobalReadingStats::hasSyncedStats();
        allDevicesGlobalStats = showAllDevicesStats ? GlobalReadingStats::loadAggregated(globalStats) : globalStats;
        bookStatsCached = false;
        updateHighlightedBookContext();
      }
      requestUpdate();
    });
  }
}

void HomeActivity::onSavedItemsOpen() {
  auto savedItems = makeUniqueNoThrow<SavedItemsHomeActivity>(renderer, mappedInput);
  if (!savedItems) {
    LOG_ERR("HOME", "OOM: saved items activity (%u bytes)", static_cast<unsigned>(sizeof(SavedItemsHomeActivity)));
    requestUpdate();
    return;
  }
  startActivityForResult(std::move(savedItems), [this](const ActivityResult&) { requestUpdate(); });
}
