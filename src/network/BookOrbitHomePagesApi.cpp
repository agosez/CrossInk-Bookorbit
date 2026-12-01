#include "BookOrbitHomePagesApi.h"

#include <ArduinoJson.h>
#include <BookOrbitCredentialStore.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>
#include <WebServer.h>

#include <array>
#include <cstdio>
#include <cstring>
#include <vector>

#include "BookOrbitHomePagesStore.h"
#include "BookOrbitHomeStore.h"
#include "CrossPointSettings.h"
#include "RecentBooksStore.h"
#include "WebDAVHandler.h"
#include "WebJsonWriter.h"
#include "activities/RenderLock.h"
#include "activities/reader/GlobalReadingStats.h"
#include "components/UITheme.h"
#include "components/themes/bookorbit/BookOrbitHomeCovers.h"
#include "components/themes/bookorbit/BookOrbitHomeText.h"
#include "components/themes/bookorbit/BookOrbitHomeUi.h"
#include "util/RecentBookData.h"
#include "util/ScreenshotUtil.h"

namespace BookOrbitHomePagesApi {
namespace {
namespace Pages = BookOrbitHomePages;
using Pages::Widget;

constexpr Pages::Template kTemplates[] = {Pages::Template::Home, Pages::Template::Library, Pages::Template::Stats,
                                          Pages::Template::Empty};
bool savedFromPortal = false;

void appendNumber(WebJsonWriter& json, const unsigned value) { json.appendUnsigned(value); }

void appendSource(WebJsonWriter& json, const BookOrbitHomeShelfSource& source) {
  json.append("{\"k\":");
  appendNumber(json, static_cast<unsigned>(source.kind));
  json.append(",\"i\":");
  json.appendJsonString(source.id);
  json.append(",\"n\":");
  json.appendJsonString(source.name);
  json.append("}");
}

void appendTiles(WebJsonWriter& json, const Pages::Config& config, const Pages::Layout layout) {
  json.append("[");
  for (int i = 0; i < Pages::slotCount(config, layout); i++) {
    const Pages::Slot slot = Pages::slotAt(config, layout, i);
    char tile[24];
    snprintf(tile, sizeof(tile), "%s[%u,%u,%u,%u]", i > 0 ? "," : "", slot.column, slot.row, slot.columns, slot.rows);
    json.append(tile);
  }
  json.append("]");
}

// A page's layout and its slots' widgets, a shelf's source with it.
void appendContent(WebJsonWriter& json, const Pages::Config& config, const Pages::Page& page) {
  json.append("\"layout\":");
  appendNumber(json, static_cast<unsigned>(page.layout));
  json.append(",\"slots\":[");
  for (int slot = 0; slot < Pages::slotCount(config, page.layout); slot++) {
    json.append(slot > 0 ? ",{\"w\":" : "{\"w\":");
    appendNumber(json, static_cast<unsigned>(page.widgets[slot]));
    if (page.widgets[slot] == Widget::Shelf) {
      json.append(",\"s\":");
      appendSource(json, BookOrbitHomeCovers::shelfSource(config, page.shelves[slot]));
    }
    json.append("}");
  }
  json.append("]");
}

// The collections, then the SmartScopes, the last refresh of the lists saved.
void appendOptions(WebJsonWriter& json) {
  json.append("\"options\":[");
  bool first = true;
  std::vector<BookOrbitHomeShelfSource> options;
  for (const BookOrbitHomeShelfKind kind : {BookOrbitHomeShelfKind::COLLECTION, BookOrbitHomeShelfKind::SMART_SCOPE}) {
    BookOrbitHomeStore::loadShelfOptions(kind, options);
    for (const BookOrbitHomeShelfSource& option : options) {
      if (!first) json.append(",");
      appendSource(json, option);
      first = false;
    }
  }
  json.append("]");
}

void appendStrings(WebJsonWriter& json, const char* name, std::initializer_list<const char*> values) {
  json.append(",\"");
  json.append(name);
  json.append("\":[");
  bool first = true;
  for (const char* value : values) {
    if (!first) json.append(",");
    json.appendJsonString(value);
    first = false;
  }
  json.append("]");
}

// What the templates' screens adapt to, as Home reads it (BookOrbitHomeUi::begin()).
Pages::DefaultInputs defaultInputs() {
  Pages::DefaultInputs inputs;
  inputs.stats = SETTINGS.shouldTrackReadingStats();
  if (!BOOKORBIT_STORE.hasCredentials()) return inputs;
  auto snapshot = makeUniqueNoThrow<BookOrbitHomeSnapshot>();
  if (snapshot && BookOrbitHomeStore::load(*snapshot)) {
    inputs.badge = snapshot->badgeThreshold > 0;
    inputs.highlight = snapshot->highlightText[0] != '\0';
  }
  return inputs;
}

void copyString(char* out, const size_t size, const char* value) {
  snprintf(out, size, "%s", value != nullptr ? value : "");
}

bool readSource(JsonVariantConst json, BookOrbitHomeShelfSource& out) {
  const int kind = json["k"] | -1;
  if (kind < 0 || kind >= BOOKORBIT_HOME_SHELF_KIND_COUNT) return false;
  out = BookOrbitHomeShelfSource{};
  out.kind = static_cast<BookOrbitHomeShelfKind>(kind);
  if (!isNamedHomeShelfKind(out.kind)) return true;
  copyString(out.id, sizeof(out.id), json["i"].as<const char*>());
  copyString(out.name, sizeof(out.name), json["n"].as<const char*>());
  return out.id[0] != '\0';
}

// The shelves the pages list together, as a sync fetches them: at most kMaxShelves.
class ShelfTable {
 public:
  explicit ShelfTable(Pages::Config& config) : config(config) {}

  // A Shelf slot's entry: the settings' own shelves keep theirs, as on the device.
  int entryFor(const BookOrbitHomeShelfSource& source) {
    if (!count(source)) return -1;
    if (BookOrbitHomeCovers::shelfSource(config, Pages::kDefaultTopShelf).sameAs(source)) {
      return Pages::kDefaultTopShelf;
    }
    if (BookOrbitHomeCovers::shelfSource(config, Pages::kDefaultBottomShelf).sameAs(source)) {
      return Pages::kDefaultBottomShelf;
    }
    for (int i = 0; i < entries; i++) {
      if (config.shelves[i].sameAs(source)) return i;
    }
    config.shelves[entries] = source;
    return entries++;
  }

  // Counts a shelf a page lists; false past the limit.
  bool count(const BookOrbitHomeShelfSource& source) {
    for (size_t i = 0; i < listedCount; i++) {
      if (listed[i].sameAs(source)) return true;
    }
    if (listedCount >= listed.size()) return false;
    listed[listedCount++] = source;
    return true;
  }

 private:
  Pages::Config& config;
  std::array<BookOrbitHomeShelfSource, Pages::kMaxShelves> listed{};
  size_t listedCount = 0;
  int entries = 0;
};

// The body's layouts and pages into config, by the store's rules. Null when they hold,
// otherwise the rule they break. A preview draws names two pages share; a save refuses them.
const char* readPages(JsonVariantConst root, Pages::Config& config, const bool namesApart) {
  JsonArrayConst layoutsJson = root["layouts"];
  if (layoutsJson.size() > static_cast<size_t>(Pages::kMaxCustomLayouts)) return "At most five layouts";
  int index = 0;
  for (JsonObjectConst layoutJson : layoutsJson) {
    Pages::CustomLayout& layout = config.layouts[index];
    JsonArrayConst tiles = layoutJson["tiles"];
    for (JsonArrayConst tile : tiles) {
      const Pages::Slot slot{tile[0] | uint8_t{0xFF}, tile[1] | uint8_t{0xFF}, tile[2] | uint8_t{0},
                             tile[3] | uint8_t{0}};
      if (!Pages::placeTile(layout, slot)) return "A layout's tile is out of place";
    }
    if (layout.count != tiles.size()) return "A layout's tiles overlap";
    // A free layout goes nameless, as the device frees one.
    if (layout.count > 0) Pages::renameLayout(config, index, layoutJson["name"] | "");
    index++;
  }
  if (namesApart && BookOrbitHomeText::layoutNameClash(config) >= 0) return "Two layouts have the same name";

  JsonArrayConst pagesJson = root["pages"];
  if (pagesJson.size() < 1 || pagesJson.size() > static_cast<size_t>(Pages::kMaxPages)) return "One to five pages";
  config.pageCount = static_cast<uint8_t>(pagesJson.size());
  ShelfTable shelves(config);
  index = 0;
  for (JsonObjectConst pageJson : pagesJson) {
    const int origin = pageJson["template"] | -1;
    if (origin < 0 || origin >= static_cast<int>(Pages::Template::Count) || (origin == 0) != (index == 0)) {
      return "Home is the first page, and only it";
    }
    Pages::PageEntry& entry = config.pages[index];
    entry.origin = static_cast<Pages::Template>(origin);
    Pages::renamePage(config, index, pageJson["name"] | "");
    if (!(pageJson["custom"] | false)) {
      // The template's screen: a Library page lists the settings' two shelves.
      if (entry.origin == Pages::Template::Library &&
          (!shelves.count(BookOrbitHomeCovers::shelfSource(config, Pages::kDefaultTopShelf)) ||
           !shelves.count(BookOrbitHomeCovers::shelfSource(config, Pages::kDefaultBottomShelf)))) {
        return "At most six different shelves";
      }
      index++;
      continue;
    }
    entry.flags = Pages::PAGE_CUSTOM;
    Pages::Page& page = entry.page;
    const int layout = pageJson["layout"] | -1;
    page.layout = static_cast<Pages::Layout>(layout);
    const int slots = layout < 0 || layout > 0xFF ? 0 : Pages::slotCount(config, page.layout);
    if (slots == 0) return "A page names an unknown layout";
    JsonArrayConst slotsJson = pageJson["slots"];
    if (slotsJson.size() > static_cast<size_t>(slots)) return "A page has more widgets than slots";
    int slot = 0;
    for (JsonObjectConst slotJson : slotsJson) {
      const int widget = slotJson["w"] | -1;
      if (widget < 0 || widget >= static_cast<int>(Widget::Count)) return "A page names an unknown widget";
      page.widgets[slot] = static_cast<Widget>(widget);
      if (page.widgets[slot] == Widget::Shelf) {
        BookOrbitHomeShelfSource source;
        if (!readSource(slotJson["s"], source)) return "A shelf names an unknown source";
        const int shelf = shelves.entryFor(source);
        if (shelf < 0) return "At most six different shelves";
        page.shelves[slot] = static_cast<uint8_t>(shelf);
      }
      slot++;
    }
    index++;
  }
  for (int page = 1; namesApart && page < config.pageCount; page++) {
    if (BookOrbitHomeText::pageNameTaken(config, page)) return "Two pages have the same name";
  }
  return nullptr;
}

// The body of a POST, read into a Config on the heap: about 1 KB, beside the network.
// Answers the request itself when it cannot.
std::unique_ptr<Pages::Config> readBody(WebServer& server, const bool namesApart) {
  if (!server.hasArg("plain")) {
    server.send(400, "text/plain", "Missing JSON body");
    return nullptr;
  }
  auto config = makeUniqueNoThrow<Pages::Config>();
  JsonDocument doc;
  if (!config) {
    LOG_ERR("HOME", "Cannot allocate the Home pages for the portal");
    server.send(503, "text/plain", "Not enough memory");
    return nullptr;
  }
  if (deserializeJson(doc, server.arg("plain"))) {
    server.send(400, "text/plain", "Invalid JSON");
    return nullptr;
  }
  if (const char* broken = readPages(doc.as<JsonVariantConst>(), *config, namesApart)) {
    server.send(400, "text/plain", broken);
    return nullptr;
  }
  return config;
}

// What Home shows of the books and the reading, as HomeActivity gathers it.
struct PreviewSource {
  std::vector<RecentBook> books;
  GlobalReadingStats stats;
  BookReadingStats currentBookStats;
  std::string chapterTitle;
  BookOrbitHomeUi::Source source;

  void load() {
    for (const RecentBook& book : RECENT_BOOKS.getBooks()) {
      if (books.size() >= static_cast<size_t>(BookOrbitHomeUi::MAX_BOOKS)) break;
      if (!RecentBooksStore::isMissing(book)) books.push_back(book);
    }
    const GlobalReadingStats local = GlobalReadingStats::load();
    stats = GlobalReadingStats::hasSyncedStats() ? GlobalReadingStats::loadAggregated(local) : local;
    source.books = &books;
    source.stats = &stats;
    source.currentBookStats = &currentBookStats;
    source.chapterTitle = &chapterTitle;
    source.recentBookCount = RECENT_BOOKS.getBooks().size();
    source.localFinishedBooks = local.completedBooks;
    if (books.empty()) return;
    const RecentBook& book = books.front();
    currentBookStats = RecentBookData::loadStats(book);
    source.currentBookProgress = RecentBookData::loadProgress(book);
    chapterTitle = RecentBookData::loadEpubChapterTitle(book);
  }
};

// The BMP to the client in packets of rows, rather than one per 60-byte row.
struct BmpStream {
  WebServer& server;
  std::unique_ptr<uint8_t[]> buffer;
  size_t length = 0;
  static constexpr size_t kSize = 1024;

  static bool write(void* context, const uint8_t* bytes, size_t size) {
    auto& stream = *static_cast<BmpStream*>(context);
    while (size > 0) {
      const size_t chunk = std::min(size, kSize - stream.length);
      memcpy(stream.buffer.get() + stream.length, bytes, chunk);
      stream.length += chunk;
      bytes += chunk;
      size -= chunk;
      if (stream.length == kSize) stream.flush();
    }
    return true;
  }

  void flush() {
    if (length > 0) server.sendContent(reinterpret_cast<const char*>(buffer.get()), length);
    length = 0;
  }
};
}  // namespace

void sendPages(WebServer& server, const bool canPreview, const bool canRefresh) {
  auto config = makeUniqueNoThrow<Pages::Config>();
  if (!config) {
    LOG_ERR("HOME", "Cannot allocate the Home pages for the portal");
    server.send(503, "text/plain", "Not enough memory");
    return;
  }
  Pages::load(*config);
  const Pages::DefaultInputs inputs = defaultInputs();

  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "application/json", "");
  WebJsonWriter json(server);
  json.append("{\"theme\":");
  json.append(UITheme::hasBookOrbitHome() ? "true" : "false");
  json.append(",\"preview\":");
  json.append(canPreview ? "true" : "false");
  json.append(",\"refresh\":");
  json.append(canRefresh && BOOKORBIT_STORE.hasCredentials() ? "true" : "false");
  json.append(",\"limits\":{\"pages\":");
  appendNumber(json, Pages::kMaxPages);
  json.append(",\"slots\":");
  appendNumber(json, Pages::kMaxSlots);
  json.append(",\"name\":");
  appendNumber(json, Pages::kNameSize - 1);
  json.append("},\"shelfWidget\":");
  appendNumber(json, static_cast<unsigned>(Widget::Shelf));

  json.append(",\"pages\":[");
  for (int i = 0; i < config->pageCount; i++) {
    const Pages::PageEntry& entry = config->pages[i];
    json.append(i > 0 ? ",{\"template\":" : "{\"template\":");
    appendNumber(json, static_cast<unsigned>(entry.origin));
    json.append((entry.flags & Pages::PAGE_CUSTOM) != 0 ? ",\"custom\":true,\"name\":" : ",\"custom\":false,\"name\":");
    json.appendJsonString(entry.name);
    json.append(",");
    appendContent(json, *config, Pages::shownPage(*config, i, inputs));
    json.append("}");
  }
  json.append("],\"defaults\":[");
  for (const Pages::Template origin : kTemplates) {
    json.append(origin != Pages::Template::Home ? ",{" : "{");
    appendContent(json, *config, Pages::defaultPage(origin, inputs));
    json.append("}");
  }
  json.append("],\"builtIn\":[");
  for (int layout = 0; layout < static_cast<int>(Pages::Layout::Count); layout++) {
    json.append(layout > 0 ? ",{\"name\":" : "{\"name\":");
    json.appendJsonString(I18N.get(BookOrbitHomeText::layoutName(static_cast<Pages::Layout>(layout))));
    json.append(",\"tiles\":");
    appendTiles(json, *config, static_cast<Pages::Layout>(layout));
    json.append("}");
  }
  json.append("],\"layouts\":[");
  for (int i = 0; i < Pages::kMaxCustomLayouts; i++) {
    json.append(i > 0 ? ",{\"name\":" : "{\"name\":");
    json.appendJsonString(config->layouts[i].name);
    json.append(",\"tiles\":");
    appendTiles(json, *config, Pages::customLayout(i));
    json.append("}");
  }
  json.append("],\"widgets\":[");
  for (int widget = 0; widget < static_cast<int>(Widget::Count); widget++) {
    if (static_cast<Widget>(widget) == Widget::Shelf) continue;
    json.append(widget > 0 ? ",{\"id\":" : "{\"id\":");
    appendNumber(json, static_cast<unsigned>(widget));
    json.append(",\"name\":");
    json.appendJsonString(I18N.get(BookOrbitHomeText::widgetName(static_cast<Widget>(widget))));
    json.append("}");
  }
  json.append("]");
  config.reset();

  appendStrings(json, "shelfKinds",
                {I18N.get(BookOrbitHomeText::shelfKindName(BookOrbitHomeShelfKind::DISCOVER)),
                 I18N.get(BookOrbitHomeText::shelfKindName(BookOrbitHomeShelfKind::RECENTLY_ADDED)),
                 I18N.get(BookOrbitHomeText::shelfKindName(BookOrbitHomeShelfKind::WANT_TO_READ)),
                 I18N.get(BookOrbitHomeText::shelfKindName(BookOrbitHomeShelfKind::COLLECTION)),
                 I18N.get(BookOrbitHomeText::shelfKindName(BookOrbitHomeShelfKind::SMART_SCOPE))});
  json.append(",");
  appendOptions(json);
  appendStrings(json, "templates", {tr(STR_HOME), tr(STR_LIBRARY), tr(STR_HOME_STATS), tr(STR_HOME_EMPTY_PAGE)});
  json.append(",\"pageFormat\":");
  json.appendJsonString(tr(STR_HOME_PAGE_NUMBER_FORMAT));
  json.append(",\"customFormat\":");
  json.appendJsonString(tr(STR_HOME_CUSTOM_LAYOUT_FORMAT));
  json.append("}");
  json.flush();
}

void receivePages(WebServer& server) {
  const auto config = readBody(server, true);
  if (!config) return;
  if (!Pages::save(*config)) {
    server.send(500, "text/plain", "Cannot save the Home pages");
    return;
  }
  LOG_INF("HOME", "Home pages saved from the portal: %u pages", static_cast<unsigned>(config->pageCount));
  savedFromPortal = true;
  server.send(200, "text/plain", "Saved");
}

void sendPreview(WebServer& server, GfxRenderer& renderer, const MappedInputManager& input) {
  if (webtransfer::rejectMutationDuringWebSocketUpload(server)) return;
  const auto config = readBody(server, false);
  if (!config) return;
  const int page = server.arg("page").toInt();
  if (page < 0 || page >= config->pageCount) {
    server.send(400, "text/plain", "No such page");
    return;
  }
  auto data = makeUniqueNoThrow<PreviewSource>();
  auto ui = makeUniqueNoThrow<BookOrbitHomeUi>(renderer, input);
  BmpStream stream{server, makeUniqueNoThrow<uint8_t[]>(BmpStream::kSize)};
  if (!data || !ui || !stream.buffer) {
    LOG_ERR("HOME", "Not enough memory for a Home preview (free %u)", static_cast<unsigned>(ESP.getFreeHeap()));
    server.send(503, "text/plain", "Not enough memory for a preview");
    return;
  }
  data->load();
  const unsigned long start = millis();
  RenderLock lock;
  ui->drawPreview(data->source, *config, page);
  const int width = renderer.getDisplayWidth();
  const int height = renderer.getDisplayHeight();
  server.setContentLength(ScreenshotUtil::framebufferBmpSize(width, height));
  server.send(200, "image/bmp", "");
  ScreenshotUtil::writeFramebufferBmp(renderer.getFrameBuffer(), width, height, &BmpStream::write, &stream);
  stream.flush();
  LOG_INF("HOME", "Home preview of page %d sent in %lu ms", page + 1, millis() - start);
}

void refreshLists(WebServer& server) {
  if (!BOOKORBIT_STORE.hasCredentials()) {
    server.send(409, "text/plain", "No BookOrbit account on the device");
    return;
  }
  if (!BookOrbitHomeStore::hasHeapForFetch()) {
    LOG_ERR("HOME", "No heap to refresh the shelf lists from the portal (free=%u maxAlloc=%u)",
            static_cast<unsigned>(ESP.getFreeHeap()), static_cast<unsigned>(ESP.getMaxAllocHeap()));
    server.send(503, "text/plain", "Not enough memory to ask the server: refresh the lists on the device");
    return;
  }
  const unsigned long start = millis();
  if (!BookOrbitHomeStore::refreshShelfOptions()) {
    server.send(502, "text/plain", "The BookOrbit server did not send the lists");
    return;
  }
  LOG_INF("HOME", "Shelf lists refreshed from the portal in %lu ms", millis() - start);
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "application/json", "");
  WebJsonWriter json(server);
  json.append("{");
  appendOptions(json);
  json.append("}");
  json.flush();
}

bool takeSavedFromPortal() {
  const bool saved = savedFromPortal;
  savedFromPortal = false;
  return saved;
}

}  // namespace BookOrbitHomePagesApi
