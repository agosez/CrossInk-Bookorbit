#pragma once

#include <FreeInkApp.h>
#include <FreeInkUIGfxRenderer.h>

#include <atomic>
#include <cstdint>
#include <memory>

#include "BookOrbitCollections.h"
#include "activities/Activity.h"
#include "util/ButtonNavigator.h"

/**
 * Submenu for BookOrbit Sync settings.
 * Shows username, password, server URL, and an authenticate option.
 *
 * Unlike KOReaderSettingsActivity there is no document-matching toggle: BookOrbit
 * always identifies documents by the binary partial-MD5 hash.
 */
class BookOrbitSettingsActivity final : public Activity {
 public:
  // Main is BookOrbit Sync itself. Home is its Home row, a page of its own: the refresh of
  // the server's collections and SmartScopes, saved to the SD card for the BookOrbit
  // theme's Customize to pick shelves from. The refresh runs in its own network boot
  // (NetworkBootTarget::BOOKORBIT_HOME_SHELVES), which opens the Home page alone with
  // networkBoot set: it fetches first, turns Wi-Fi off, and leaving restarts to Home. One
  // class for both pages keeps the C3 from paying for a second list screen.
  enum class Page : uint8_t { Main, Home, Collections };

  explicit BookOrbitSettingsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, Page page = Page::Main,
                                     bool networkBoot = false);

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override { return fetching; }

 private:
  // FreeInkApp hosts the settings list (themed rows, touch routing); the
  // header stays on GUI.drawHeader for the battery indicator.
  using UiApp = freeink::ui::FreeInkApp<12, 4>;

  ButtonNavigator buttonNavigator;

  size_t selectedIndex = 0;

  freeink::ui::GfxRendererTarget uiTarget;  // must precede `app`: the app holds a reference to it
  UiApp app;
  // render() rebuilds the app's interaction table; loop() only routes touch
  // snapshots against it while this is true (the two run on different tasks).
  std::atomic<bool> uiReady{false};
  int visibleRows = 1;  // rows per page at the current scale; set by the screen builder
  int topIndex = 0;     // viewport scroll position, decoupled from the selection

  static void listScreen(UiApp::ScreenType& screen, void* user);
  static void onRowEvent(const freeink::ui::ActionEvent& event, void* user);
  void buildListScreen(UiApp::ScreenType& screen);

  void handleSelection();
  int rowCount() const;

  // The Home page.
  void handleHomeSelection();
  void fetchShelfOptions();
  void leaveHome();
  void selectCollectionRow();
  void toggleSource();
  // Each change is on the card at once, as on the other settings pages: no way out loses it.
  // On failure, puts the error popup up.
  bool saveCollections();
  enum class SourcePage { Root, Collections, SmartScopes };
  SourcePage sourcePage = SourcePage::Root;
  // Holds the saved sources until a single fetch supplies both checklists.
  BookOrbitCollections::Sources collectionOptions;
  std::unique_ptr<uint16_t[]> selectedRows;
  size_t selectedSourceCount = 0;
  size_t firstScope = 0;
  bool deleteOnRemoval = false;
  bool syncAutomatically = false;
  size_t sourceOffset() const;
  void connectForOptions();
  void setSourcePage(SourcePage next);  // Caller holds RenderLock.
  bool pickerReady = false;

  const Page page;
  const bool networkBoot;
  // What the last refresh saved, counted under the render lock.
  unsigned optionCollections = 0;
  unsigned optionScopes = 0;
  bool hasShelfOptions = false;  // a refresh has saved a list, possibly empty
  bool fetching = false;         // the network boot's refresh, under its popup
  bool fetchPending = false;
  bool fetchOnline = false;  // Wi-Fi came up for the network boot's refresh
  bool fetchFailed = false;
  unsigned long failedAt = 0;
};
