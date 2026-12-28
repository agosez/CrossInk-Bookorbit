#pragma once
#include <HalDisplay.h>
#include <ScreenInsets.h>

#include <array>
#include <atomic>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "./FileBrowserActivity.h"
#include "QuickActions.h"
#include "activities/Activity.h"
#include "activities/reader/BookReadingStats.h"
#include "activities/reader/GlobalReadingStats.h"
#include "components/CoverGridHomeUi.h"
#include "components/OptionPopup.h"
#include "components/themes/bookorbit/BookOrbitHomeUi.h"
#include "util/ButtonNavigator.h"

struct RecentBook;
struct Rect;

class HomeActivity final : public Activity {
 public:
  // Keep one rendered carousel frame in RAM. Additional frames remain available
  // through the SD snapshot cache and are paged in on demand.
  static constexpr int kCarouselFrameCount = 1;
  // Must be >= LyraCarouselMetrics::values.homeRecentBooksCount (asserted in .cpp)
  static constexpr int kMaxCachedBooks = 3;

 private:
#ifdef SIMULATOR
  friend struct BookmarkListSmokeTest;
  friend struct EpubReaderCompletionSmokeTest;
  friend struct PluginCatalogSmokeTest;
  friend struct ScreenCalibrationSmokeTest;
#endif
  ButtonNavigator buttonNavigator;
  std::unique_ptr<CoverGridHomeUi> coverGridUi;
  std::unique_ptr<BookOrbitHomeUi> bookOrbitUi;
  bool gridHasContinueReading = false;
  int selectorIndex = 0;
  int lastCarouselBookIndex = 0;  // remembered position when leaving carousel row
  int heldCoverIndex = -1;
  int carouselCoverTouchDownIndex = -1;
  bool carouselCoverTouchDownWasSelected = false;
  // Touch menus use a momentary pressed state. Keep it separate from the
  // keyboard selection so a returned Home screen cannot retain an icon tint.
  int carouselMenuTouchDownIndex = -1;
  // Rows per page of the Lyra home menu, as the render task last drew it; the loop's swipe
  // paging reads it from the other task.
  // 0 until the first render.
  std::atomic<int> lyraMenuPageItems{0};
  bool recentsLoading = false;
  bool recentsLoaded = false;
  // Set by the BookOrbit theme's first paint; upstream no longer tracks it for its themes.
  bool firstRenderDone = false;
  // Silent restarts keep the panel's previous frame. The first Home paint may
  // need a clean waveform so X4 panels do not diff against a WiFi screen.
  HalDisplay::RefreshMode initialRefreshMode = HalDisplay::FAST_REFRESH;
  bool hasReadingStats = false;
  bool hasBookmarks = false;
  bool hasClippings = false;
  bool hasPlugins = false;
  bool minimalMenuOpen = false;
  bool minimalSuppressInitialFrontRelease = false;
  bool homeBookSwapLongPressHandled = false;
  bool quickActionsLongPowerHandled = false;
  int minimalMenuIndex = 0;
  int minimalHomeNavIndex = -1;
  bool coverRendered = false;      // Track if cover has been rendered once
  bool coverBufferStored = false;  // Track if cover buffer is stored
  // Cached cover pixels already include Dark Mode's image-polarity correction.
  // They must be redrawn rather than reused when the output polarity changes.
  bool coverBufferInverted = false;
  // Home can be entered while Back is still held (e.g. leaving Settings with
  // Back): ignore that stale release until a fresh press is seen here.
  bool backPressSeen = false;
  OptionPopup quickActionsPopup;
  // What Customize opens once the popup on screen has closed: a popup's callback cannot
  // show another in its place. The slot is the widget list's, the layout the layout
  // list's, the template the new page's, the move the way Customize reopens on.
  enum class EditorPopup : uint8_t {
    None,
    Customize,
    Collections,
    SmartScopes,
    ShelfLimit,
    NewPage,
    NamePage,
    RenamePage,
    DeletePage,
    RestorePages,
    Layouts,
    LayoutActions,
    LayoutName,
    LayoutInUse,
    TileLimit,
  };
  EditorPopup pendingEditorPopup = EditorPopup::None;
  int pendingEditorSlot = 0;
  int pendingEditorLayout = 0;
  int pendingPageMove = 0;
  BookOrbitHomePages::Template pendingPageTemplate = BookOrbitHomePages::Template::Empty;
  // The collections or SmartScopes the shelf list shows, while it is open: at most 64 of
  // 67 bytes.
  std::vector<BookOrbitHomeShelfSource> shelfOptions;
  uint8_t* coverBuffer = nullptr;  // HomeActivity's own buffer for cover image
  size_t coverBufferSize = 0;      // Bytes allocated to coverBuffer
  // Logical rect last passed to drawRecentBookCover. The cover snapshot only
  // needs to cover this region, not the entire framebuffer, so we cache the
  // tile instead of all 48 KB. Set in render() before the call.
  int coverRectX = 0;
  int coverRectY = 0;
  int coverRectW = 0;
  int coverRectH = 0;
  float currentBookProgressPercent = -1.0f;
  std::string currentBookChapterTitle;
  BookReadingStats currentBookStats;
  GlobalReadingStats globalStats;
  GlobalReadingStats allDevicesGlobalStats;
  bool showAllDevicesStats = false;

  // Per-book stats and progress cached at onEnter() to avoid SD reads during navigation.
  std::array<BookReadingStats, kMaxCachedBooks> cachedBookStats{};
  std::array<float, kMaxCachedBooks> cachedBookProgress{};
  bool bookStatsCached = false;

  uint8_t* carouselFrames[kCarouselFrameCount] = {};
  bool carouselFramesReady = false;
  bool carouselFramesInverted = false;
  bool carouselWarmupPending = false;
  ScreenInsets insetsBeforeFrontlightPanel;
  uint8_t themeBeforeFrontlightPanel = 0;
  uint8_t scaleBeforeFrontlightPanel = 0;
  uint32_t filenameFontBeforeFrontlightPanel = 0;
  uint8_t statusSizeBeforeFrontlightPanel = 0;

  std::vector<RecentBook> recentBooks;
  const HomeMenuItem initialMenuItem;
  std::string initialBookPath;

  void openHomeBook(const std::string& path);
  static void onFileBrowserOpen();
  static void onMinimalBrowseOpen();
  void onContinueReading();
  static void onLibraryOpen();
  static void onSettingsOpen();
  static void onFileTransferOpen();
  static void onPluginsOpen();
  void onReadingStatsOpen();
  void onSavedItemsOpen();

  int getMenuItemCount() const;
  bool storeCoverBuffer();    // Store frame buffer for cover image
  bool restoreCoverBuffer();  // Restore frame buffer from stored cover
  void freeCoverBuffer();     // Free the stored cover buffer
  void invalidateCoverCache();
  void invalidatePolarityMismatchedCaches();
  void preRenderCarouselFrames();
  void freeCarouselFrames();
  bool allocateCarouselFrameSlots(int targetFrameCount);
  bool saveCarouselFrameToDisk(uint64_t cacheKeyHash, int bookCount, int bookIdx, int slotIdx);
  bool loadCarouselFrameFromDisk(uint64_t cacheKeyHash, int bookCount, int bookIdx, int slotIdx);
  static int chooseCarouselEvictionSlot(int centerIdx, int bookCount,
                                        std::optional<int> protectedBookIdx = std::nullopt);
  void renderCarouselFrameToCurrentBuffer(int bookIdx);
  void renderCarouselFrame(int bookIdx, int slotIdx);
  int getHighlightedBookIndex() const;
  int getVisibleRecentBookCount() const;
  bool canSwapHomeBook() const;
  void showNextRecentBookOnHome();
  // Whether the caller already holds the (non-recursive) RenderLock, as
  // ActivityManager does around onFrontlightPanelClosed().
  enum class RenderLockHeld : uint8_t { No, Yes };
  void updateHighlightedBookContext(bool allowChapterTitleRead = true, RenderLockHeld lockHeld = RenderLockHeld::No);
  void loadRecentBooks(int maxBooks);
  // Returns true when Home needs a repaint for new artwork or to clear progress.
  bool loadCoverGridThumbnails();
  void activateCoverGridSelection();
  void beginBookOrbitUi();
  bool waitingForInitialFrontRelease();
  void openMinimalMenu();
  void loopBookOrbitHome();
  void activateBookOrbitStop(const BookOrbitHomeUi::Stop& stop);
  void loadBookOrbitThumbnails();
  // The menu's Customize: its choices for the page on screen, then the page's editor.
  // The page's move that way selected (-1 left, 1 right), after a move; Edit otherwise.
  void openBookOrbitCustomize(int selectedMove = 0);
  void loopBookOrbitEditor();
  void openBookOrbitWidgetPicker(int slot);
  void openBookOrbitShelfList(int slot, BookOrbitHomeShelfKind kind);
  void chooseBookOrbitShelf(int slot, const BookOrbitHomeShelfSource& source);
  void showPendingEditorPopup();
  void finishBookOrbitEdit();
  // Pages after Home: added from a template and named, renamed, deleted.
  void openBookOrbitNewPage();
  void openBookOrbitPageName(bool renaming);
  void openBookOrbitPageDeletion();
  void openBookOrbitRestorePages();
  // The layouts drawn on the device, and the drawing of one over the page on screen.
  void openBookOrbitLayouts();
  void openBookOrbitLayoutActions(int index);
  void openBookOrbitLayoutName(int index);
  void startBookOrbitDrawing(int index);
  void loopBookOrbitDrawing();
  void openBookOrbitTileSizes(int cell);
  void finishBookOrbitDrawing();
  void showBookOrbitMessage(StrId message);
  void reloadBookOrbitPages();
  bool syncNewBookOrbitShelves();
  bool handleCoverLongPress();
  void showBookActionMenu(int index);
  void reloadAfterBookAction(const std::string& bookPath);
  void loadAllBookStats();
  void loadRecentCovers(int coverHeight);

 public:
  explicit HomeActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                        HomeMenuItem initialMenuItemValue = HomeMenuItem::NONE,
                        HalDisplay::RefreshMode initialRefreshModeValue = HalDisplay::FAST_REFRESH,
                        std::string initialBookPathValue = {})
      : Activity("Home", renderer, mappedInput),
        initialRefreshMode(initialRefreshModeValue),
        initialMenuItem(initialMenuItemValue),
        initialBookPath(std::move(initialBookPathValue)) {}
  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool isHomeActivity() const override { return true; }
  bool allowPowerAsConfirmInReaderMode() const override { return quickActionsPopup.isActive(); }
  bool blocksGlobalInput() const override { return quickActionsPopup.isActive(); }
  bool handleShortcutAction(CrossPointSettings::SHORT_PWRBTN action) override;
  std::string getCurrentBookPath() const override;
  std::string getCurrentBookTitle() const override;
  std::unique_ptr<Activity> createFrontlightReadingStatsActivity() override;
  void onFrontlightPanelOpened() override;
  void onFrontlightPanelClosed() override;
};
