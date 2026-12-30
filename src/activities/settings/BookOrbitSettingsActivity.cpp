#include "BookOrbitSettingsActivity.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "BookOrbitCredentialStore.h"
#include "BookOrbitHomeStore.h"
#include "MappedInputManager.h"
#include "SdCardFontSystem.h"
#include "SilentRestart.h"
#include "activities/ActivityManager.h"
#include "activities/network/BookOrbitBackStop.h"
#include "activities/network/WifiSelectionActivity.h"
#include "activities/settings/BookOrbitAuthActivity.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "components/UIThemeTokens.h"
#include "components/UiAppHelpers.h"
#include "fontIds.h"
#include "network/SavedWifiConnect.h"

namespace fui = freeink::ui;

namespace {
constexpr int MENU_ITEMS = 12;
// The folder row reuses the OPDS strings: "Download Folder" and "SD Root" are
// generic and already translated in every language file.
const StrId menuNames[MENU_ITEMS] = {StrId::STR_USERNAME,
                                     StrId::STR_PASSWORD,
                                     StrId::STR_BOOKORBIT_SERVER_URL,
                                     StrId::STR_AUTHENTICATE,
                                     StrId::STR_BOOKORBIT_CATALOG,
                                     StrId::STR_OPDS_DOWNLOAD_FOLDER,
                                     StrId::STR_SYNC_BEHAVIOR,
                                     StrId::STR_BOOKORBIT_SYNC_ON_SLEEP,
                                     StrId::STR_BOOKORBIT_SYNC_SCOPE,
                                     StrId::STR_BOOKORBIT_READ_ELSEWHERE,
                                     StrId::STR_BOOKORBIT_SYNC_COLLECTIONS,
                                     StrId::STR_HOME};
constexpr int SYNC_SCOPE_ROW = 8;
constexpr int READ_ELSEWHERE_ROW = 9;
constexpr int COLLECTIONS_ROW = 10;
constexpr int HOME_ROW = 11;
enum class PickerRow { Collections, SmartScopes, DeleteOnRemoval, Automatic, SyncNow };
constexpr StrId pickerNames[] = {StrId::STR_HOME_COLLECTION, StrId::STR_HOME_SMART_SCOPE,
                                 StrId::STR_COLLECTION_DELETE_ON_REMOVAL, StrId::STR_COLLECTION_SYNC_AUTOMATICALLY,
                                 StrId::STR_HOME_SYNC_NOW};
// The Home page: the refresh of the lists Customize picks shelves from.
constexpr int HOME_ITEMS = 1;
constexpr int REFRESH_ROW = 0;
const StrId homeNames[HOME_ITEMS] = {StrId::STR_HOME_REFRESH_LISTS};
constexpr unsigned long FAILURE_MESSAGE_MS = 2500;
constexpr fui::ActionId ACTION_ROW = 1;

// Mirrors OpdsServerListActivity's normalizeDownloadFolder: "" for the SD root,
// otherwise a leading and no trailing slash, so folder + "/file.epub" is a path.
std::string normalizeDownloadFolder(std::string folder) {
  while (!folder.empty() && (folder.front() == ' ' || folder.front() == '\t')) folder.erase(folder.begin());
  while (!folder.empty() && (folder.back() == ' ' || folder.back() == '\t')) folder.pop_back();
  if (folder.empty() || folder == "/") return "";
  if (folder.front() != '/') folder.insert(folder.begin(), '/');
  while (folder.size() > 1 && folder.back() == '/') folder.pop_back();
  return folder;
}
}  // namespace

BookOrbitSettingsActivity::BookOrbitSettingsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                                     const Page page, const bool networkBoot)
    : Activity("BookOrbitSettings", renderer, mappedInput),
      uiTarget(makeUiTarget(renderer)),
      app(uiTarget, uiTarget.deviceContext()),
      page(page),
      networkBoot(networkBoot) {}

size_t BookOrbitSettingsActivity::sourceOffset() const {
  return sourcePage == SourcePage::SmartScopes ? firstScope : 0;
}

void BookOrbitSettingsActivity::setSourcePage(SourcePage next) {
  uiReady = false;
  selectedIndex = 0;
  if (next == SourcePage::Root && sourcePage == SourcePage::SmartScopes)
    selectedIndex = static_cast<size_t>(PickerRow::SmartScopes);
  sourcePage = next;
  topIndex = 0;
}

int BookOrbitSettingsActivity::rowCount() const {
  if (page == Page::Collections) {
    if (sourcePage == SourcePage::Root) return sizeof(pickerNames) / sizeof(pickerNames[0]);
    if (!selectedRows) return 0;
    return sourcePage == SourcePage::Collections ? firstScope : collectionOptions.size() - firstScope;
  }
  return page == Page::Home ? HOME_ITEMS : MENU_ITEMS;
}

void BookOrbitSettingsActivity::onRowEvent(const fui::ActionEvent& event, void* user) {
  auto* self = static_cast<BookOrbitSettingsActivity*>(user);
  if (event.value < 0 || event.value >= self->rowCount()) return;
  self->selectedIndex = static_cast<size_t>(event.value);
  // Activation opens a keyboard/sub-activity or repaints a new value; a
  // lingering flash would gray an unrelated row.
  self->app.clearTapFlash();
  self->handleSelection();
}

void BookOrbitSettingsActivity::onEnter() {
  Activity::onEnter();

  selectedIndex = networkBoot ? REFRESH_ROW : 0;
  uiReady = false;
  visibleRows = 1;
  topIndex = 0;
  applySharedUiTheme(app, uiTarget);
  app.on(ACTION_ROW, &BookOrbitSettingsActivity::onRowEvent, this);
  app.setScreen(&BookOrbitSettingsActivity::listScreen, this);
  // The network boot counts the lists once its refresh is over: its TLS session comes first.
  if (page == Page::Home && !networkBoot) {
    hasShelfOptions = BookOrbitHomeStore::countShelfOptions(optionCollections, optionScopes);
  }
  if (page == Page::Collections) {
    BookOrbitCollections::Selection saved;
    const auto loaded = BookOrbitCollections::load(saved);
    RenderLock lock(*this);
    collectionOptions = std::move(saved.sources);
    selectedSourceCount = collectionOptions.size();
    deleteOnRemoval = saved.deleteOnRemoval;
    syncAutomatically = saved.automatic;
    pickerReady = loaded != BookOrbitCollections::Load::Failed;
    if (!pickerReady) {
      LOG_ERR("BookOrbit", "Cannot read saved collection settings");
      fetchFailed = true;
      failedAt = millis();
    }
  } else if (networkBoot) {
    connectForOptions();
  }
  requestUpdate();
}

void BookOrbitSettingsActivity::connectForOptions() {
  {
    RenderLock lock(*this);
    fetching = true;
  }
  startActivityForResult(std::make_unique<WifiSelectionActivity>(renderer, mappedInput),
                         [this](const ActivityResult& result) {
                           // Run the blocking fetch on the next loop, outside the activity callback.
                           fetchOnline = !result.isCancelled;
                           fetchPending = true;
                         });
}

void BookOrbitSettingsActivity::onExit() { Activity::onExit(); }

void BookOrbitSettingsActivity::loop() {
  if (fetchPending) {
    fetchPending = false;
    fetchShelfOptions();
    return;
  }
  if (fetching) return;
  if (fetchFailed) {
    if (millis() - failedAt < FAILURE_MESSAGE_MS) return;
    if (page == Page::Collections && !pickerReady) {
      leaveHome();
      return;
    }
    fetchFailed = false;
    requestUpdate();
  }
  if (TouchHeaderBackButton::wasTapped(mappedInput, renderer) ||
      mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    if (sourcePage != SourcePage::Root) {
      RenderLock lock(*this);
      setSourcePage(SourcePage::Root);
      lock.unlock();
      requestUpdate();
    } else if (page != Page::Main) {
      leaveHome();
    } else {
      finishAfterBackPress();
    }
    return;
  }

  const int count = rowCount();
  if (!count) return;
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    handleSelection();
    return;
  }

  // Touch goes through the FreeInkApp: render() registered the row hit rects;
  // route the snapshot and let onRowEvent dispatch.
  if (uiReady) {
    const fui::InputSnapshot snap = touchSnapshotFrom(mappedInput);
    if (snap.touchPressed || snap.touchReleased) {
      const auto event = app.route(snap);
      if (app.invalidated()) requestUpdate();
      if (event) return;  // dispatched to onRowEvent
    }
  }

  const auto swipe = mappedInput.wasSwipe();
  if (swipe == MappedInputManager::SwipeDir::Up || swipe == MappedInputManager::SwipeDir::Down) {
    topIndex = scrollListBy(topIndex, swipe == MappedInputManager::SwipeDir::Up ? visibleRows : -visibleRows,
                            visibleRows, count);
    requestUpdate();
    return;
  }
  buttonNavigator.onNext([this, count] {
    selectedIndex = (selectedIndex + 1) % count;
    topIndex = followListSelection(static_cast<int>(selectedIndex), topIndex, visibleRows, count);
    requestUpdate();
  });

  buttonNavigator.onPrevious([this, count] {
    selectedIndex = (selectedIndex + count - 1) % count;
    topIndex = followListSelection(static_cast<int>(selectedIndex), topIndex, visibleRows, count);
    requestUpdate();
  });
}

void BookOrbitSettingsActivity::handleSelection() {
  if (page == Page::Collections) {
    selectCollectionRow();
  } else if (page == Page::Home) {
    handleHomeSelection();
  } else if (selectedIndex == 0) {
    // Username
    startActivityForResult(std::make_unique<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_BOOKORBIT_USERNAME),
                                                                   BOOKORBIT_STORE.getUsername(), 64, InputType::Text),
                           [this](const ActivityResult& result) {
                             if (!result.isCancelled) {
                               const auto& kb = std::get<KeyboardResult>(result.data);
                               BOOKORBIT_STORE.setCredentials(kb.text, BOOKORBIT_STORE.getPassword());
                               BOOKORBIT_STORE.saveToFile();
                             }
                           });
  } else if (selectedIndex == 1) {
    // Password
    startActivityForResult(std::make_unique<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_BOOKORBIT_PASSWORD),
                                                                   BOOKORBIT_STORE.getPassword(), 64, InputType::Text),
                           [this](const ActivityResult& result) {
                             if (!result.isCancelled) {
                               const auto& kb = std::get<KeyboardResult>(result.data);
                               BOOKORBIT_STORE.setCredentials(BOOKORBIT_STORE.getUsername(), kb.text);
                               BOOKORBIT_STORE.saveToFile();
                             }
                           });
  } else if (selectedIndex == 2) {
    // Server URL - prefill with https:// if empty to save typing
    const std::string currentUrl = BOOKORBIT_STORE.getServerUrl();
    const std::string prefillUrl = currentUrl.empty() ? "https://" : currentUrl;
    startActivityForResult(std::make_unique<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_BOOKORBIT_SERVER_URL),
                                                                   prefillUrl, 128, InputType::Url),
                           [this](const ActivityResult& result) {
                             if (!result.isCancelled) {
                               const auto& kb = std::get<KeyboardResult>(result.data);
                               const std::string urlToSave =
                                   (kb.text == "https://" || kb.text == "http://") ? "" : kb.text;
                               BOOKORBIT_STORE.setServerUrl(urlToSave);
                               BOOKORBIT_STORE.saveToFile();
                             }
                           });
  } else if (selectedIndex == 3) {
    // Authenticate
    if (!BOOKORBIT_STORE.hasCredentials()) {
      // Can't authenticate without credentials - just show message briefly
      return;
    }
    // Replaces this screen rather than stacking on top of it, so the TLS handshake gets
    // the memory the settings stack was holding (see ActivityManager::goToBookOrbitAuth).
    activityManager.goToBookOrbitAuth();
  } else if (selectedIndex == 4) {
    // Browse Catalog
    if (!BOOKORBIT_STORE.hasCredentials()) {
      return;
    }
    activityManager.goToBookOrbitCatalog();
  } else if (selectedIndex == 5) {
    // Catalog download folder ("" = SD root); created on first download.
    startActivityForResult(
        std::make_unique<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_OPDS_DOWNLOAD_FOLDER),
                                                BOOKORBIT_STORE.getDownloadFolder(), 64, InputType::Text),
        [this](const ActivityResult& result) {
          if (!result.isCancelled) {
            const auto& kb = std::get<KeyboardResult>(result.data);
            BOOKORBIT_STORE.setDownloadFolder(normalizeDownloadFolder(kb.text));
            BOOKORBIT_STORE.saveToFile();
          }
        });
  } else if (selectedIndex == 6) {
    const auto current = BOOKORBIT_STORE.getSyncBehavior();
    BOOKORBIT_STORE.setSyncBehavior(current == BookOrbitSyncBehavior::ASK_EVERY_TIME
                                        ? BookOrbitSyncBehavior::SMART
                                        : BookOrbitSyncBehavior::ASK_EVERY_TIME);
    BOOKORBIT_STORE.saveToFile();
    requestUpdate();
  } else if (selectedIndex == 7) {
    BOOKORBIT_STORE.setSyncOnSleep(!BOOKORBIT_STORE.getSyncOnSleep());
    BOOKORBIT_STORE.saveToFile();
    requestUpdate();
  } else if (selectedIndex == SYNC_SCOPE_ROW) {
    BOOKORBIT_STORE.setSyncAllBooks(!BOOKORBIT_STORE.getSyncAllBooks());
    BOOKORBIT_STORE.saveToFile();
    requestUpdate();
  } else if (selectedIndex == READ_ELSEWHERE_ROW) {
    BOOKORBIT_STORE.setDownloadReadElsewhere(!BOOKORBIT_STORE.getDownloadReadElsewhere());
    BOOKORBIT_STORE.saveToFile();
    requestUpdate();
  } else if (selectedIndex == COLLECTIONS_ROW) {
    if (!BOOKORBIT_STORE.hasCredentials()) {
      selectedIndex = 0;
      topIndex = 0;
      requestUpdate();
    } else {
      silentRestartToNetwork(NetworkBootTarget::BOOKORBIT_HOME_SHELVES,
                             BOOKORBIT_HOME_SHELVES_PAYLOAD_PICK_COLLECTIONS);
    }
  } else if (selectedIndex == HOME_ROW) {
    startActivityForResult(std::make_unique<BookOrbitSettingsActivity>(renderer, mappedInput, Page::Home),
                           [](const ActivityResult&) {});
  }
}

void BookOrbitSettingsActivity::selectCollectionRow() {
  if (sourcePage == SourcePage::Root) {
    const auto row = static_cast<PickerRow>(selectedIndex);
    switch (row) {
      case PickerRow::Collections:
      case PickerRow::SmartScopes: {
        RenderLock lock(*this);
        setSourcePage(row == PickerRow::Collections ? SourcePage::Collections : SourcePage::SmartScopes);
        lock.unlock();
        if (!selectedRows) connectForOptions();
        requestUpdate();
        break;
      }
      case PickerRow::DeleteOnRemoval:
      case PickerRow::Automatic: {
        bool& setting = row == PickerRow::Automatic ? syncAutomatically : deleteOnRemoval;
        const auto toggle = [this, &setting] {
          RenderLock lock(*this);
          setting = !setting;
        };
        toggle();
        if (!saveCollections()) toggle();
        requestUpdate();
        break;
      }
      case PickerRow::SyncNow:
        // The sync needs a settings file, even when nothing was ever chosen.
        if (saveCollections()) {
          silentRestartToNetwork(NetworkBootTarget::BOOKORBIT_COLLECTION_SYNC);
        } else {
          requestUpdate();
        }
        break;
    }
    return;
  }
  toggleSource();
  // The list keeps showing what is on the card.
  if (!saveCollections()) toggleSource();
  requestUpdate();
}

void BookOrbitSettingsActivity::toggleSource() {
  RenderLock lock(*this);
  const auto row = static_cast<uint16_t>(sourceOffset() + selectedIndex);
  auto* end = selectedRows.get() + selectedSourceCount;
  auto* found = std::find(selectedRows.get(), end, row);
  if (found == end) {
    selectedRows[selectedSourceCount++] = row;
  } else {
    std::move(found + 1, end, found);
    --selectedSourceCount;
  }
}

bool BookOrbitSettingsActivity::saveCollections() {
  if (BookOrbitCollections::save(collectionOptions, deleteOnRemoval, syncAutomatically, selectedRows.get(),
                                 selectedSourceCount)) {
    return true;
  }
  LOG_ERR("BookOrbit", "Cannot save the collection settings");
  RenderLock lock(*this);
  fetchFailed = true;
  failedAt = millis();
  return false;
}

void BookOrbitSettingsActivity::handleHomeSelection() {
  // Without an account there is no server to ask.
  if (BOOKORBIT_STORE.hasCredentials()) silentRestartToNetwork(NetworkBootTarget::BOOKORBIT_HOME_SHELVES);
}

void BookOrbitSettingsActivity::fetchShelfOptions() {
  bool fetched = false;
  bool cancelled = false;
  if (fetchOnline) {
    sdFontSystem.releaseForNetwork(renderer);
    if (requestUpdateAndWait() != RequestUpdateResult::Rendered) {
      LOG_ERR("BookOrbit", "Shelf options refresh could not be shown");
    }
    const BookOrbitBackStop stop(mappedInput, TouchHeaderBackButton::headerRect(renderer, mappedInput));
    if (page == Page::Collections) {
      BookOrbitCollections::Sources available;
      auto order = BookOrbitCollections::options(available, collectionOptions);
      fetched = static_cast<bool>(order);
      if (fetched) {
        RenderLock lock(*this);
        firstScope =
            std::find_if(available.begin(), available.end(),
                         [](const auto& source) { return source.kind == BookOrbitHomeShelfKind::SMART_SCOPE; }) -
            available.begin();
        collectionOptions.swap(available);
        selectedRows = std::move(order);
        uiReady = false;
      }
    } else {
      fetched = BookOrbitHomeStore::refreshShelfOptions();
    }
    cancelled = stop.stopped();
    SavedWifiConnect::disconnect();
  }
  {
    RenderLock lock(*this);
    if (page == Page::Home) hasShelfOptions = BookOrbitHomeStore::countShelfOptions(optionCollections, optionScopes);
    if (page == Page::Collections && !fetched) setSourcePage(SourcePage::Root);
    fetching = false;
    fetchFailed = fetchOnline && !fetched && !cancelled;
  }
  failedAt = millis();
  requestUpdate();
}

void BookOrbitSettingsActivity::leaveHome() {
  // Leave the dedicated network boot and restore the normal Home session.
  if (networkBoot) {
    silentRestart();
    return;
  }
  finishAfterBackPress();
}

void BookOrbitSettingsActivity::listScreen(UiApp::ScreenType& screen, void* user) {
  static_cast<BookOrbitSettingsActivity*>(user)->buildListScreen(screen);
}

void BookOrbitSettingsActivity::buildListScreen(UiApp::ScreenType& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  // Content below the GUI.drawHeader band, above the button hints.
  screen.setContentMargin(
      fui::Insets{static_cast<int16_t>(metrics.topPadding + TouchHeaderBackButton::height(metrics, mappedInput)), 0,
                  static_cast<int16_t>(metrics.buttonHintsHeight), 0});
  screen.spacer(static_cast<int16_t>(metrics.verticalSpacing));
  const int count = rowCount();
  if (!count) {
    if (page == Page::Collections && sourcePage != SourcePage::Root && !selectedRows) return;
    const auto area = screen.body();
    UITheme::drawCenteredWrappedText(renderer, Rect{area.x, area.y, area.width, area.height}, UI_10_FONT_ID, area.y,
                                     tr(STR_NO_ENTRIES), 1);
    return;
  }

  fui::ListProps props;
  props.count = static_cast<uint16_t>(count);
  props.selectedIndex = static_cast<int16_t>(selectedIndex);
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;
  props.valueInset = 8;
  const auto rows = configureUiList(props, screen.theme(), screen.body(), UiListRowType::SingleLine);
  visibleRows = rows > 0 ? rows : 1;
  topIndex = scrollListBy(topIndex, 0, visibleRows, count);
  props.topIndex = static_cast<uint16_t>(topIndex);
  if (page == Page::Collections) {
    props.rowProviderCtx = this;
    props.rowProvider = [](void* ctx, uint16_t index, fui::ListItem& item) {
      auto& self = *static_cast<BookOrbitSettingsActivity*>(ctx);
      item.actionValue = index;
      if (self.sourcePage == SourcePage::Root) {
        item.label = I18N.get(pickerNames[index]);
        if (static_cast<PickerRow>(index) == PickerRow::DeleteOnRemoval)
          item.value = self.deleteOnRemoval ? tr(STR_ON) : tr(STR_OFF);
        if (static_cast<PickerRow>(index) == PickerRow::Automatic)
          item.value = self.syncAutomatically ? tr(STR_ON) : tr(STR_OFF);
        return;
      }
      const auto row = self.sourceOffset() + index;
      item.label = self.collectionOptions[row].name;
      const auto* first = self.selectedRows.get();
      const auto* end = first + self.selectedSourceCount;
      const bool checked = std::find(first, end, row) != end;
      item.value = checked ? tr(STR_ON) : tr(STR_OFF);
    };
    screen.list(props);
    return;
  }

  // Per-render owned value strings; items point into them for the draw only.
  std::vector<std::string> values(count);
  const bool hasCredentials = BOOKORBIT_STORE.hasCredentials();
  for (int i = 0; i < count; i++) {
    if (page == Page::Home) {
      if (hasShelfOptions) {
        char counts[48];
        snprintf(counts, sizeof(counts), tr(STR_HOME_SHELF_OPTIONS_FORMAT), optionCollections, optionScopes);
        values[i] = counts;
      }
    } else if (i == 0) {
      const auto username = BOOKORBIT_STORE.getUsername();
      values[i] = username.empty() ? tr(STR_NOT_SET) : username;
    } else if (i == 1) {
      values[i] = BOOKORBIT_STORE.getPassword().empty() ? tr(STR_NOT_SET) : "******";
    } else if (i == 2) {
      const auto serverUrl = BOOKORBIT_STORE.getServerUrl();
      values[i] = serverUrl.empty() ? tr(STR_NOT_SET) : serverUrl;
    } else if (i == 5) {
      const std::string& folder = BOOKORBIT_STORE.getDownloadFolder();
      values[i] = folder.empty() ? tr(STR_OPDS_SD_ROOT) : folder;
    } else if (i == 6) {
      values[i] = BOOKORBIT_STORE.getSyncBehavior() == BookOrbitSyncBehavior::SMART ? tr(STR_SMART_SYNC)
                                                                                    : tr(STR_ASK_EVERY_TIME);
    } else if (i == 7) {
      values[i] = BOOKORBIT_STORE.getSyncOnSleep() ? tr(STR_ON) : tr(STR_OFF);
    } else if (i == SYNC_SCOPE_ROW) {
      values[i] =
          BOOKORBIT_STORE.getSyncAllBooks() ? tr(STR_BOOKORBIT_SYNC_ALL_BOOKS) : tr(STR_BOOKORBIT_SYNC_CURRENT_BOOK);
    } else if (i == READ_ELSEWHERE_ROW) {
      values[i] = BOOKORBIT_STORE.getDownloadReadElsewhere() ? tr(STR_DOWNLOAD) : tr(STR_BOOKORBIT_READ_ELSEWHERE_ASK);
    } else if (i == HOME_ROW) {
      // A page of its own: no value.
    } else {
      // Authenticate and Browse Catalog both need credentials to do anything.
      values[i] = hasCredentials ? "" : std::string("[") + tr(STR_SET_CREDENTIALS_FIRST) + "]";
    }
  }

  std::vector<fui::ListItem> items;
  items.reserve(count);
  for (int i = 0; i < count; i++) {
    fui::ListItem item;
    item.label = I18N.get(page == Page::Home ? homeNames[i] : menuNames[i]);
    if (!values[i].empty()) item.value = values[i].c_str();
    item.actionValue = static_cast<int16_t>(i);
    items.push_back(item);
  }

  props.items = items.data();
  screen.list(props);
}

void BookOrbitSettingsActivity::render(RenderLock&&) {
  renderer.clearScreen();

  // Header via GUI.drawHeader (already FreeInkUI-themed) for the battery
  // indicator; the rest of the screen renders through the app.
  const Rect header = TouchHeaderBackButton::headerRect(renderer, mappedInput);
  const char* title = sourcePage == SourcePage::Collections   ? tr(STR_HOME_COLLECTION)
                      : sourcePage == SourcePage::SmartScopes ? tr(STR_HOME_SMART_SCOPE)
                      : page == Page::Collections             ? tr(STR_BOOKORBIT_SYNC_COLLECTIONS)
                      : page == Page::Home                    ? tr(STR_HOME)
                                                              : tr(STR_BOOKORBIT_SYNC);
  if (mappedInput.hasTouchHardware()) {
    TouchHeaderBackButton::draw(renderer, uiTarget, header, title, false);
  } else {
    GUI.drawHeader(renderer, header, title);
  }

  uiReady = false;
  app.render();
  uiReady = true;
  const auto labels = mappedInput.mapLabels(fetching ? tr(STR_CANCEL) : tr(STR_BACK), fetching ? "" : tr(STR_SELECT),
                                            fetching ? "" : tr(STR_DIR_UP), fetching ? "" : tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  if (fetching || fetchFailed) {
    GUI.drawPopup(renderer, fetching ? tr(STR_LOADING) : tr(STR_BOOKORBIT_CATALOG_ERROR));
  }

  renderer.displayBuffer();
}
