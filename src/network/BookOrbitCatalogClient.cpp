#include "BookOrbitCatalogClient.h"

#include <ArduinoJson.h>
#ifdef SIMULATOR
#include <ArduinoJsonStringCompat.h>
#endif
#include <HalStorage.h>
#include <Logging.h>
#include <strings.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

#include "BookOrbitCollectionPage.h"
#include "BookOrbitCredentialStore.h"
#include "BookOrbitHomeShelfSource.h"
#include "BookOrbitHomeStore.h"
#include "BookOrbitJsonFilter.h"
#include "BookOrbitServer.h"
#include "BookOrbitSyncClient.h"
#include "DaysFromCivil.h"
#include "activities/reader/ReadingStatsUtils.h"

bool BookOrbitCatalogClient::lastFetchBadResponse = false;

namespace {
void readCatalogDelivery(JsonObjectConst file, BookOrbitCatalogFile& out) {
  out.devicePath = file["devicePath"] | "";
  out.contentVersion = file["contentVersion"] | "";
  const std::string_view hash = file["fileHash"] | "";
  if (hash.size() == 32) out.fileHash = hash;
}

// Classify a response body that failed to parse as JSON, for actionable logs.
const char* classifyBody(const char* body, size_t len) {
  size_t i = 0;
  while (i < len && (body[i] == ' ' || body[i] == '\t' || body[i] == '\r' || body[i] == '\n')) {
    i++;
  }
  if (i >= len) return "empty response";
  if (body[i] == '<') return "HTML response";
  if (body[i] != '{' && body[i] != '[') return "non-JSON response";
  return "malformed JSON";
}

std::string urlEncode(const std::string& s) {
  std::string out;
  out.reserve(s.size() * 3);
  for (unsigned char c : s) {
    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
      out += static_cast<char>(c);
    } else {
      char buf[4];
      snprintf(buf, sizeof(buf), "%%%02X", c);
      out += buf;
    }
  }
  return out;
}

std::vector<HttpDownloader::Header> authHeaders() {
  std::vector<HttpDownloader::Header> headers;
  headers.reserve(6);
  headers.emplace_back("Accept", "application/json");
  // We cannot decompress responses; keep proxies from picking gzip for us.
  headers.emplace_back("Accept-Encoding", "identity");
  headers.emplace_back("x-auth-user", BOOKORBIT_STORE.getUsername());
  headers.emplace_back("x-auth-key", BOOKORBIT_STORE.getMd5Password());
  if (BOOKORBIT_STORE.sendsCfAccessToken()) {
    headers.emplace_back("CF-Access-Client-Id", BOOKORBIT_STORE.getCfClientId());
    headers.emplace_back("CF-Access-Client-Secret", BOOKORBIT_STORE.getCfClientSecret());
  }
  return headers;
}

// How long the server has to answer a listing or send a cover. A book's download keeps the
// downloader's own, longer, wait.
constexpr uint32_t ANSWER_TIMEOUT_MS = 30000;

// After a failed request: one that got no HTTP status may have lost the server.
void noteAnswer() {
  if (HttpDownloader::lastHttpStatus <= 0) BookOrbitServer::lost();
}

// Minimal ArduinoJson input adapter over FsFile, which lacks Stream's readBytes().
struct FileJsonReader {
  FsFile& file;
  int read() { return file.read(); }
  size_t readBytes(char* buffer, size_t length) {
    const int n = file.read(buffer, length);
    return n > 0 ? static_cast<size_t>(n) : 0;
  }
};

// Catalog responses carry full book metadata (descriptions, series, covers...) and can
// exceed the largest free heap block, especially while the TLS session is still holding
// tens of KB. Buffering them in a std::string aborts on OOM (throwing operator new with
// -fno-exceptions), so stream the body to a temp file on SD instead and parse it from
// there with a filter that keeps only the handful of fields we actually read.
bool fetchJson(const std::string& url, const JsonDocument& filter, JsonDocument& outDoc) {
  constexpr char TMP_PATH[] = "/.crosspoint/bookorbit_catalog.json";
  BookOrbitCatalogClient::lastFetchBadResponse = false;

  // Several attempts: TLS on the C3 runs with a few KB of headroom, so a fetch can fail
  // on a transient allocation race; a fresh connection usually succeeds. Such a failure is
  // quick: a server that kept the first attempt waiting is not asked again.
  constexpr int MAX_ATTEMPTS = 3;
  constexpr int MAX_ATTEMPTS_REFUSED = 2;
  constexpr uint32_t RETRY_WITHIN_MS = 10000;
  HttpDownloader::DownloadOptions options;
  options.maxAttempts = 1;
  options.timeoutMs = ANSWER_TIMEOUT_MS;
  options.shouldCancel = BookOrbitServer::stopRequested;
  // wolfSSL rather than mbedTLS: the latter needs more heap than this chip has to spare
  // while parsing a modern certificate chain, which is what makes catalog fetches fail with
  // MBEDTLS_ERR_X509_FATAL_ERROR against servers on Let's Encrypt's four-certificate path.
  options.transport = HttpDownloader::Transport::WOLFSSL;
  // Credentials: sent only to the request's own origin, never across a redirect.
  const auto headers = authHeaders();
  options.headers = &headers;
  HttpDownloader::DownloadError err = HttpDownloader::HTTP_ERROR;
  const uint32_t started = millis();
  for (int attempt = 1;; attempt++) {
    if (!BookOrbitServer::reachable(url)) {
      HttpDownloader::lastHttpStatus = 0;
      break;
    }
    err = HttpDownloader::downloadToFile(url, TMP_PATH, nullptr, nullptr, "", "", options);
    if (err == HttpDownloader::OK) break;
    noteAnswer();
    LOG_ERR("BookOrbit", "Catalog fetch attempt %d failed (err=%d, http=%d)", attempt, static_cast<int>(err),
            HttpDownloader::lastHttpStatus);
    if (err == HttpDownloader::ABORTED || millis() - started >= RETRY_WITHIN_MS ||
        attempt == (HttpDownloader::lastHttpStatus >= 300 ? MAX_ATTEMPTS_REFUSED : MAX_ATTEMPTS)) {
      break;
    }
  }
  if (err != HttpDownloader::OK) {
    // The server was reachable but didn't serve this path: 404/405 = endpoint missing
    // (BookOrbit version without the KOReader catalog API, or wrong server URL); a
    // final 3xx status = a proxy/SSO layer bouncing us away from the API (e.g. a
    // login redirect loop hitting the redirect limit).
    const int status = HttpDownloader::lastHttpStatus;
    if (status == 404 || status == 405 || (status >= 300 && status < 400)) {
      BookOrbitCatalogClient::lastFetchBadResponse = true;
    }
    LOG_ERR("BookOrbit", "Catalog request failed (err=%d, http=%d): %s", static_cast<int>(err), status, url.c_str());
    return false;
  }

  FsFile file;
  if (!Storage.openFileForRead("BookOrbit", TMP_PATH, file)) {
    LOG_ERR("BookOrbit", "Failed to reopen catalog response");
    Storage.remove(TMP_PATH);
    return false;
  }

  FileJsonReader reader{file};
  const DeserializationError error = deserializeJson(outDoc, reader, DeserializationOption::Filter(filter));

  // ArduinoJson's lenient mode parses an HTML page as a bare string and returns Ok,
  // so a parse "success" alone doesn't prove we got the catalog API: every catalog
  // endpoint returns a JSON object, and anything else is a bad response.
  const bool wrongShape = !error && !outDoc.is<JsonObject>();

  if (error || wrongShape) {
    // The server answered, but not with the catalog API's JSON. Log what it actually
    // sent (classification + preview) so a wrong server URL, a proxy serving the web
    // app, or a BookOrbit version without the catalog API is diagnosable from serial.
    BookOrbitCatalogClient::lastFetchBadResponse = true;
    char preview[97];
    size_t previewLen = 0;
    if (file.seek(0)) {
      const int n = file.read(preview, sizeof(preview) - 1);
      previewLen = n > 0 ? static_cast<size_t>(n) : 0;
    }
    for (size_t i = 0; i < previewLen; i++) {
      const char c = preview[i];
      preview[i] = (c == '\r' || c == '\n' || c == '\t') ? ' ' : c;
    }
    preview[previewLen] = '\0';
    LOG_ERR("BookOrbit", "Catalog response is not the catalog API: %s (%s, http=%d, %u bytes, preview=\"%s\")",
            error ? error.c_str() : "not a JSON object", classifyBody(preview, previewLen),
            HttpDownloader::lastHttpStatus, (unsigned)file.fileSize(), preview);
  }

  file.close();
  Storage.remove(TMP_PATH);
  return !error && !wrongShape;
}

// Sections we can browse: direct book listings plus the
// authors/series/collections/libraries/smart-scopes drill-down facets.
constexpr const char* SUPPORTED_SECTIONS[] = {
    "recent", "continue-reading", "all-books", "authors", "series", "collections", "libraries", "smart-scopes",
};

bool isSupportedSection(const std::string& sectionId) {
  for (const char* id : SUPPORTED_SECTIONS) {
    if (sectionId == id) return true;
  }
  return false;
}
}  // namespace

bool BookOrbitCatalogClient::fetchRootSections(std::vector<BookOrbitCatalogSection>& outSections) {
  outSections.clear();
  if (!BOOKORBIT_STORE.hasCredentials()) return false;

  const std::string url = BOOKORBIT_STORE.getBaseUrl() + "/plugin/catalog/root";
  JsonDocument filter;
  filter["sections"][0]["section"] = true;
  filter["sections"][0]["title"] = true;
  JsonDocument doc;
  if (!fetchJson(url, filter, doc)) return false;

  for (JsonObjectConst section : doc["sections"].as<JsonArrayConst>()) {
    const char* id = section["section"] | "";
    if (!isSupportedSection(id)) continue;  // skip sections we don't support browsing
    BookOrbitCatalogSection entry;
    entry.id = id;
    entry.title = std::string(section["title"] | id);
    outSections.push_back(std::move(entry));
  }
  return true;
}

namespace {
// The books listing URL for one page of a query. Only EPUBs can be downloaded, so
// the server drops audiobook-only and other non-EPUB records: it filters before
// paginating, which keeps pages full and `total` accurate, and keeps mixed-format
// records that include an EPUB.
// withLetters asks for the listing's letter buckets, which the server ranks over the whole
// listing: only worth it on a title or author sort's first page.
std::string booksUrl(const BookOrbitBookQuery& query, const int page, const int size, const bool withLetters = false) {
  if (!query.shelf.empty()) {
    return BOOKORBIT_STORE.getBaseUrl() + "/plugin/catalog/dashboard/sections/" + urlEncode(query.shelf);
  }
  std::string url = BOOKORBIT_STORE.getBaseUrl() + "/plugin/catalog/books?page=" + std::to_string(page) +
                    "&size=" + std::to_string(size) + "&format=epub";
  if (withLetters) url += "&buckets=true";
  if (!query.sort.empty()) {
    url += "&sort=" + urlEncode(query.sort);
  }
  if (!query.order.empty()) {
    url += "&order=" + urlEncode(query.order);
  }
  if (!query.readStatus.empty()) {
    url += "&readStatus=" + urlEncode(query.readStatus);
  }
  if (!query.query.empty()) {
    url += "&q=" + urlEncode(query.query);
  }
  if (!query.author.empty()) {
    url += "&author=" + urlEncode(query.author);
  }
  // Mirror BookOrbit's own plugin: prefer the numeric series id, fall back to name.
  if (!query.seriesId.empty()) {
    url += "&seriesId=" + urlEncode(query.seriesId);
  } else if (!query.series.empty()) {
    url += "&series=" + urlEncode(query.series);
  }
  if (!query.collectionId.empty()) {
    url += "&collectionId=" + urlEncode(query.collectionId);
  }
  if (!query.smartScopeId.empty()) {
    url += "&smartScopeId=" + urlEncode(query.smartScopeId);
  }
  if (!query.libraryId.empty()) {
    url += "&libraryId=" + urlEncode(query.libraryId);
  }
  if (!query.ids.empty()) {
    url += "&ids=" + urlEncode(query.ids);
  }
  return url;
}

bool listsEpub(JsonArrayConst formats) {
  for (JsonVariantConst format : formats) {
    const char* name = format.as<const char*>();
    if (name && strcasecmp(name, "epub") == 0) return true;
  }
  return false;
}

// "2026-11-04T23:13:15.399Z" as UTC epoch seconds; 0 when it does not read as one.
uint32_t parseUtcTimestamp(const char* text) {
  int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0;
  if (!text || sscanf(text, "%4d-%2d-%2dT%2d:%2d:%2d", &year, &month, &day, &hour, &minute, &second) != 6) return 0;
  if (year < 1970 || month < 1 || month > 12 || day < 1 || day > 31 || hour > 23 || minute > 59) return 0;
  const int32_t days = daysFromCivil(year, static_cast<unsigned>(month), static_cast<unsigned>(day));
  return static_cast<uint32_t>(days) * 86400u + static_cast<uint32_t>(hour * 3600 + minute * 60 + second);
}

// The book fields every listing row carries; the ones a sort needs come from the caller.
BookOrbitCatalogBook bookFromItem(JsonObjectConst item) {
  BookOrbitCatalogBook book;
  book.id = item["id"] | 0;
  book.title = std::string(item["title"] | "");
  JsonArrayConst authors = item["authors"].as<JsonArrayConst>();
  if (!authors.isNull() && authors.size() > 0) {
    book.author = std::string(authors[0].as<const char*>() ? authors[0].as<const char*>() : "");
  }
  return book;
}

}  // namespace

int BookOrbitCatalogClient::fetchBookTotal(const BookOrbitBookQuery& query) {
  JsonDocument filter;
  filter["total"] = true;
  JsonDocument doc;
  if (!fetchJson(booksUrl(query, 1, 1), filter, doc)) {
    LOG_ERR("BookOrbit", "Book total unavailable for sort=%s readStatus=%s", query.sort.c_str(),
            query.readStatus.c_str());
    return -1;
  }
  return doc["total"] | -1;
}

bool BookOrbitCatalogClient::fetchReadStatuses(const int64_t* bookIds, const size_t count,
                                               void (*found)(size_t index, const char* status, uint32_t lastReadAt,
                                                             void* context),
                                               void* context) {
  if (!BOOKORBIT_STORE.hasCredentials() || bookIds == nullptr || count == 0 || found == nullptr) return false;
  BookOrbitBookQuery query;
  for (size_t i = 0; i < count; i++) {
    if (!query.ids.empty()) query.ids += ',';
    query.ids += std::to_string(bookIds[i]);
  }
  JsonDocument filter;
  bookOrbitSetFilter(filter, R"({"items":[{"id":true,"readStatus":true,"lastReadAt":true}]})");
  JsonDocument doc;
  if (!fetchJson(booksUrl(query, 1, static_cast<int>(count)), filter, doc)) {
    LOG_ERR("BookOrbit", "Read statuses unavailable for %u books", static_cast<unsigned>(count));
    return false;
  }
  // A server without the ids filter lists its first books instead: only the ids asked for
  // are passed on.
  for (JsonObjectConst item : doc["items"].as<JsonArrayConst>()) {
    const int64_t id = item["id"] | 0;
    for (size_t i = 0; i < count; i++) {
      if (bookIds[i] == id) found(i, item["readStatus"] | "", parseUtcTimestamp(item["lastReadAt"] | ""), context);
    }
  }
  return true;
}

bool BookOrbitCatalogClient::fetchRecentlyRead(const size_t count,
                                               void (*found)(const BookOrbitBookInProgress& book, void* context),
                                               void* context) {
  if (!BOOKORBIT_STORE.hasCredentials() || count == 0 || found == nullptr) return false;
  JsonDocument filter;
  bookOrbitSetFilter(
      filter, R"({"items":[{"id":true,"lastReadAt":true,"progressPercentage":true,"title":true,"authors":true}]})");
  JsonDocument doc;
  if (!fetchJson(booksUrl(sectionBookQuery("continue-reading"), 1, static_cast<int>(count)), filter, doc)) {
    LOG_ERR("BookOrbit", "Books in progress unavailable");
    return false;
  }
  for (JsonObjectConst item : doc["items"].as<JsonArrayConst>()) {
    BookOrbitBookInProgress book;
    book.id = item["id"] | 0;
    if (book.id <= 0) continue;
    book.lastReadAt = parseUtcTimestamp(item["lastReadAt"] | "");
    const float percent = item["progressPercentage"] | 0.0f;
    book.percent = static_cast<int>(std::min(std::max(percent, 0.0f), 100.0f) + 0.5f);
    book.title = item["title"] | "";
    book.author = item["authors"][0] | "";
    found(book, context);
  }
  return true;
}

BookOrbitBookQuery BookOrbitCatalogClient::sectionBookQuery(const std::string& sectionId) {
  BookOrbitBookQuery query;
  if (sectionId == "continue-reading") {
    query.sort = "recently_read";
    query.readStatus = "reading";
  } else if (sectionId == "all-books") {
    query.sort = "title";
  } else if (sectionId == WANT_TO_READ_SHELF) {
    query.shelf = WANT_TO_READ_SHELF;
  } else {
    query.sort = "recently_added";
  }
  return query;
}

bool BookOrbitCatalogClient::fetchCatalogCounts(BookOrbitCatalogCounts& outCounts) {
  outCounts = BookOrbitCatalogCounts{};
  if (!BOOKORBIT_STORE.hasCredentials()) return false;

  // The want-to-read shelf rides along with the dashboard. A server without dashboard
  // sections ignores the parameter, and the missing shelf hides the root's entry for it.
  const std::string url =
      BOOKORBIT_STORE.getBaseUrl() + "/plugin/catalog/dashboard?section=" + std::string(WANT_TO_READ_SHELF);
  JsonDocument filter;
  bookOrbitSetFilter(filter, R"({"browseCounts":{"libraries":true,"authors":true,"series":true,"collections":true,)"
                             R"("smartScopes":true},"section":{"books":[{"formats":true}]}})");
  JsonDocument doc;
  if (!fetchJson(url, filter, doc)) return false;

  outCounts.libraries = doc["browseCounts"]["libraries"] | -1;
  outCounts.authors = doc["browseCounts"]["authors"] | -1;
  outCounts.series = doc["browseCounts"]["series"] | -1;
  outCounts.collections = doc["browseCounts"]["collections"] | -1;
  outCounts.smartScopes = doc["browseCounts"]["smartScopes"] | -1;
  JsonArrayConst shelf = doc["section"]["books"].as<JsonArrayConst>();
  if (!shelf.isNull()) {
    outCounts.wantToRead = 0;
    for (JsonObjectConst book : shelf) {
      if (listsEpub(book["formats"].as<JsonArrayConst>())) outCounts.wantToRead++;
    }
  }
  // Free the dashboard document before the next two requests' TLS sessions.
  doc.clear();

  // "Recently added" lists the same books as "All books", in another order.
  outCounts.totalBooks = fetchBookTotal(sectionBookQuery("all-books"));
  outCounts.inProgress = fetchBookTotal(sectionBookQuery("continue-reading"));
  return true;
}

namespace {
bool hasEpubFormat(JsonVariantConst formats) {
  for (JsonVariantConst format : formats.as<JsonArrayConst>()) {
    const char* name = format.as<const char*>();
    if (name != nullptr && strcasecmp(name, "epub") == 0) return true;
  }
  return false;
}

uint32_t hashText(const char* text) {
  uint32_t hash = 2166136261u;
  for (; text != nullptr && *text != '\0'; text++) {
    hash = (hash ^ static_cast<uint8_t>(*text)) * 16777619u;
  }
  return hash;
}

template <size_t N>
void copyText(char (&out)[N], const char* text) {
  snprintf(out, N, "%s", text != nullptr ? text : "");
}

int readBooks(JsonArrayConst books, BookOrbitHomeBook* out, const int capacity) {
  int count = 0;
  for (JsonObjectConst book : books) {
    if (count >= capacity) break;
    const int32_t id = book["id"] | 0;
    if (id == 0 || !hasEpubFormat(book["formats"])) continue;
    BookOrbitHomeBook& entry = out[count++];
    entry.id = id;
    entry.coverVersion = hashText(book["updatedAt"] | "");
    entry.hasCover = book["hasCover"] | false;
    const float progress = book["progressPercentage"] | -1.0f;
    entry.progress =
        progress >= 0.0f ? static_cast<uint8_t>(std::min(progress + 0.5f, 100.0f)) : BookOrbitHomeBook::NO_PROGRESS;
    copyText(entry.title, book["title"] | "");
  }
  return count;
}
}  // namespace

bool BookOrbitCatalogClient::fetchHomeDashboard(BookOrbitHomeSnapshot& out, HalFile& yearOut) {
  if (!BOOKORBIT_STORE.hasCredentials()) return false;

  JsonDocument filter;
  bookOrbitSetFilter(
      filter, R"({"displayName":true,"totalBooks":true,"browseCounts":{"authors":true,"series":true,)"
              R"("collections":true},"continueReading":[{"id":true,"title":true,"formats":true,"hasCover":true,)"
              R"("updatedAt":true,"progressPercentage":true}],"discover":[{"id":true,"title":true,"formats":true,)"
              R"("hasCover":true,"updatedAt":true,"progressPercentage":true}],"readingGoal":{"goalBooks":true,)"
              R"("completedBooks":true,"year":true},"readingStreak":{"currentStreak":true,"longestStreak":true,)"
              R"("lastSevenDays":true},"highlightOfTheDay":{"text":true,"bookTitle":true},)"
              R"("readingYear":{"startDate":true,"minutes":true},"achievements":{"next":{"name":true,)"
              R"("threshold":true,"currentProgress":true}}})");

  JsonDocument doc;
  if (!fetchJson(BOOKORBIT_STORE.getBaseUrl() + "/plugin/catalog/dashboard", filter, doc)) return false;

  copyText(out.displayName, doc["displayName"] | "");
  out.totalBooks = doc["totalBooks"] | -1;
  out.authors = doc["browseCounts"]["authors"] | -1;
  out.series = doc["browseCounts"]["series"] | -1;
  out.collections = doc["browseCounts"]["collections"] | -1;
  out.goalBooks = doc["readingGoal"]["goalBooks"] | 0;  // null when no goal is configured
  out.goalCompleted = doc["readingGoal"]["completedBooks"] | 0;
  out.goalYear = doc["readingGoal"]["year"] | 0;
  out.currentStreak = doc["readingStreak"]["currentStreak"] | 0;
  out.longestStreak = doc["readingStreak"]["longestStreak"] | 0;
  out.lastSevenDays = 0;
  int dayBit = 0;
  for (JsonVariantConst read : doc["readingStreak"]["lastSevenDays"].as<JsonArrayConst>()) {
    if (dayBit < 7 && (read | false)) out.lastSevenDays |= static_cast<uint8_t>(1u << dayBit);
    dayBit++;
  }
  copyText(out.highlightText, doc["highlightOfTheDay"]["text"] | "");
  copyText(out.highlightBook, doc["highlightOfTheDay"]["bookTitle"] | "");
  JsonObjectConst nextBadge = doc["achievements"]["next"].as<JsonObjectConst>();
  copyText(out.badgeName, nextBadge["name"] | "");
  out.badgeThreshold = nextBadge["threshold"] | 0;
  out.badgeProgress = nextBadge["currentProgress"] | 0;
  out.continueCount = static_cast<uint8_t>(readBooks(doc["continueReading"].as<JsonArrayConst>(), out.continueReading,
                                                     BookOrbitHomeSnapshot::CONTINUE_COUNT));
  for (int i = 0; i < out.shelfCount && i < BookOrbitHomeSnapshot::SHELVES; i++) {
    BookOrbitHomeShelf& shelf = out.shelves[i];
    if (shelf.source.kind != BookOrbitHomeShelfKind::DISCOVER) continue;
    shelf.count = static_cast<uint8_t>(
        readBooks(doc["discover"].as<JsonArrayConst>(), shelf.books, BookOrbitHomeShelf::BOOK_COUNT));
  }

  out.yearDayCount = 0;
  unsigned year = 0;
  unsigned month = 0;
  unsigned day = 0;
  const char* startDate = doc["readingYear"]["startDate"] | "";
  if (sscanf(startDate, "%u-%u-%u", &year, &month, &day) == 3) {
    ReadingStatsDate first;
    first.year = static_cast<uint16_t>(year);
    first.month = static_cast<uint8_t>(month);
    first.day = static_cast<uint8_t>(day);
    if (first.isValid()) {
      out.yearFirstDay = readingStatsDayIndex(first);
      for (JsonVariantConst minutes : doc["readingYear"]["minutes"].as<JsonArrayConst>()) {
        const uint16_t value = minutes | 0;
        if (yearOut.write(reinterpret_cast<const uint8_t*>(&value), sizeof(value)) != sizeof(value)) {
          LOG_ERR("BookOrbit", "Cannot write the year's minutes");
          return false;
        }
        out.yearDayCount++;
      }
    }
  }
  return true;
}

HttpDownloader::DownloadError BookOrbitCatalogClient::downloadThumbnail(const int64_t bookId, const char* destPath,
                                                                        bool (*shouldStop)()) {
  if (!BOOKORBIT_STORE.hasCredentials()) return HttpDownloader::HTTP_ERROR;

  // BookOrbit stores every book thumbnail as a JPEG and streams the file as-is, so the
  // payload is small (tens of KB) and needs no resume machinery.
  const std::string url =
      BOOKORBIT_STORE.getBaseUrl() + "/plugin/catalog/books/" + std::to_string(bookId) + "/thumbnail";
  HttpDownloader::DownloadOptions options;
  const auto headers = authHeaders();
  options.headers = &headers;
  options.transport = HttpDownloader::Transport::WOLFSSL;
  options.maxAttempts = 2;
  options.timeoutMs = ANSWER_TIMEOUT_MS;
  options.shouldCancel = shouldStop != nullptr ? shouldStop : BookOrbitServer::stopRequested;
  if (!BookOrbitServer::reachable(url)) {
    HttpDownloader::lastHttpStatus = 0;
    return HttpDownloader::HTTP_ERROR;
  }
  const auto result = HttpDownloader::downloadToFile(url, destPath, nullptr, nullptr, "", "", std::move(options));
  if (result != HttpDownloader::OK) noteAnswer();
  return result;
}

bool BookOrbitCatalogClient::fetchBooks(const BookOrbitBookQuery& query, const int page, BookOrbitBookPage& outPage) {
  outPage = BookOrbitBookPage{};
  if (!BOOKORBIT_STORE.hasCredentials()) return false;

  if (!query.shelf.empty()) {
    // A shelf is one short list in the server's order, and it is not narrowed to EPUBs.
    JsonDocument filter;
    bookOrbitSetFilter(filter, R"({"section":{"books":[{"id":true,"title":true,"authors":true,"formats":true}]}})");
    JsonDocument doc;
    if (!fetchJson(booksUrl(query, page, PAGE_SIZE), filter, doc)) return false;
    JsonArrayConst books = doc["section"]["books"].as<JsonArrayConst>();
    outPage.books.reserve(books.size());
    for (JsonObjectConst item : books) {
      if (listsEpub(item["formats"].as<JsonArrayConst>())) outPage.books.push_back(bookFromItem(item));
    }
    outPage.total = static_cast<int>(outPage.books.size());
    outPage.pageSize = std::max(outPage.total, 1);
    return true;
  }

  const std::string sort = query.sort.empty() ? "recently_added" : query.sort;
  const bool bySeries = sort == "series";
  const bool byDateAdded = sort == "recently_added";
  const bool withLetters = page == 1 && (sort == "title" || sort == "author");
  const std::string url = booksUrl(query, page, PAGE_SIZE, withLetters);

  JsonDocument filter;
  bookOrbitSetFilter(filter,
                     R"({"page":true,"total":true,"size":true,"items":[{"id":true,"title":true,"authors":true}]})");
  // Only what the sort's list sections need: a series name per row costs heap.
  if (bySeries) filter["items"][0]["seriesName"] = true;
  if (byDateAdded) filter["items"][0]["addedAt"] = true;
  if (withLetters) {
    filter["buckets"][0]["key"] = true;
    filter["buckets"][0]["index"] = true;
  }
  JsonDocument doc;
  if (!fetchJson(url, filter, doc)) return false;

  outPage.page = doc["page"] | page;
  outPage.total = doc["total"] | 0;
  outPage.pageSize = doc["size"] | PAGE_SIZE;

  outPage.books.reserve(doc["items"].size());
  for (JsonObjectConst item : doc["items"].as<JsonArrayConst>()) {
    BookOrbitCatalogBook book = bookFromItem(item);
    if (bySeries) book.series = std::string(item["seriesName"] | "");
    if (byDateAdded) book.addedAt = parseUtcTimestamp(item["addedAt"] | "");
    outPage.books.push_back(std::move(book));
  }
  JsonArrayConst letters = doc["buckets"].as<JsonArrayConst>();
  outPage.letters.reserve(letters.size());
  for (JsonObjectConst bucket : letters) {
    const char* key = bucket["key"] | "#";
    outPage.letters.push_back({key[0] ? key[0] : '#', bucket["index"] | 0});
  }
  return true;
}

bool BookOrbitCatalogClient::fetchSectionEntries(const std::string& sectionId, const int page,
                                                 BookOrbitFacetPage& outPage, const bool verifySection) {
  outPage = BookOrbitFacetPage{};
  if (!BOOKORBIT_STORE.hasCredentials()) return false;

  std::string url = BOOKORBIT_STORE.getBaseUrl() + "/plugin/catalog/sections/" + urlEncode(sectionId);
  if (page > 1) {
    url += "?page=" + std::to_string(page);
  }

  JsonDocument filter;
  bookOrbitSetFilter(
      filter,
      R"({"section":true,"page":true,"hasNext":true,"items":[{"id":true,"title":true,"count":true,"seriesId":true}]})");
  JsonDocument doc;
  if (!fetchJson(url, filter, doc)) return false;

  if (verifySection &&
      (doc["section"] != sectionId.c_str() || !doc["items"].is<JsonArray>() ||
       (!doc["page"].isNull() && doc["page"] != page) || (!doc["hasNext"].isNull() && !doc["hasNext"].is<bool>())))
    return false;
  outPage.page = doc["page"] | page;
  outPage.hasNext = doc["hasNext"] | false;

  outPage.entries.reserve(doc["items"].size());
  for (JsonObjectConst item : doc["items"].as<JsonArrayConst>()) {
    BookOrbitFacetEntry entry;
    entry.id = std::string(item["id"] | "");
    entry.title = std::string(item["title"] | entry.id.c_str());
    entry.count = item["count"] | 0;
    // seriesId can be numeric or string depending on server version; normalize.
    if (!item["seriesId"].isNull()) {
      if (item["seriesId"].is<const char*>()) {
        entry.seriesId = std::string(item["seriesId"] | "");
      } else {
        entry.seriesId = std::to_string(item["seriesId"] | 0LL);
      }
    }
    outPage.entries.push_back(std::move(entry));
  }
  return true;
}

bool BookOrbitCatalogClient::fetchBookDetail(const int64_t bookId, BookOrbitBookDetail& outDetail,
                                             const bool requireId) {
  outDetail = BookOrbitBookDetail{};
  if (!BOOKORBIT_STORE.hasCredentials()) return false;

  // BookOrbit's own KOReader plugin always sends a deviceId with detail requests
  // (the server uses it for per-device read state); mirror that with the same
  // per-reader id BookOrbitSyncClient reports as device_id in progress updates.
  const std::string url = BOOKORBIT_STORE.getBaseUrl() + "/plugin/catalog/books/" + std::to_string(bookId) +
                          "?deviceId=" + BookOrbitSyncClient::deviceId();
  JsonDocument filter;
  bookOrbitSetFilter(filter,
                     R"({"id":true,"title":true,"authors":true,"files":[{"id":true,"format":true,"sizeBytes":true,)"
                     R"("devicePath":true,"downloadVariant":true,"fileHash":true,"contentVersion":true}]})");
  JsonDocument doc;
  if (!fetchJson(url, filter, doc)) return false;

  outDetail.id = doc["id"] | (requireId ? 0LL : bookId);
  outDetail.title = std::string(doc["title"] | "");
  JsonArrayConst authors = doc["authors"].as<JsonArrayConst>();
  if (!authors.isNull() && authors.size() > 0) {
    outDetail.author = std::string(authors[0].as<const char*>() ? authors[0].as<const char*>() : "");
  }

  outDetail.files.reserve(doc["files"].size());
  for (JsonObjectConst file : doc["files"].as<JsonArrayConst>()) {
    BookOrbitCatalogFile entry;
    entry.id = file["id"] | 0;
    entry.format = std::string(file["format"] | "");
    entry.sizeBytes = file["sizeBytes"] | 0;
    readCatalogDelivery(file, entry);
    // The download request carries it as is: only the values the server's query accepts.
    const std::string_view variant = file["downloadVariant"] | "";
    if (variant == "original" || variant == "audioless_epub") entry.downloadVariant = variant;
    outDetail.files.push_back(std::move(entry));
  }
  return true;
}

HttpDownloader::DownloadError BookOrbitCatalogClient::downloadFile(const int64_t fileId, const std::string& variant,
                                                                   const std::string& destPath,
                                                                   HttpDownloader::ProgressCallback progress,
                                                                   bool* cancelFlag,
                                                                   HttpDownloader::DownloadOptions options) {
  if (!BOOKORBIT_STORE.hasCredentials()) return HttpDownloader::HTTP_ERROR;

  // Without a variant the server streams the file whole and with no validator, so a dropped
  // transfer can only start over. Naming the variant it would deliver anyway sends the same
  // bytes through its delivery route, which honours Range under a strong ETag. Servers before
  // 3.4.0 ignore the query and keep the old behaviour.
  std::string url = BOOKORBIT_STORE.getBaseUrl() + "/plugin/catalog/files/" + std::to_string(fileId) + "/download";
  if (!variant.empty()) url += "?variant=" + variant;
  const auto headers = authHeaders();
  options.headers = &headers;
  // Same transport and trust as the JSON endpoints: this request carries the same
  // credentials, and mbedTLS cannot complete the handshake on this hardware.
  options.transport = HttpDownloader::Transport::WOLFSSL;
  if (!BookOrbitServer::reachable(url)) {
    HttpDownloader::lastHttpStatus = 0;
    return BookOrbitServer::stopRequested() ? HttpDownloader::ABORTED : HttpDownloader::HTTP_ERROR;
  }
  const auto result =
      HttpDownloader::downloadToFile(url, destPath, std::move(progress), cancelFlag, "", "", std::move(options));
  if (result != HttpDownloader::OK) noteAnswer();
  return result;
}

bool BookOrbitCatalogClient::hasCollectionManifest(bool& supported) {
  supported = false;
  JsonDocument filter, doc;
  filter["capabilities"] = true;
  if (!fetchJson(BOOKORBIT_STORE.getBaseUrl() + "/plugin/version", filter, doc)) {
    return HttpDownloader::lastHttpStatus == 404;
  }
  for (JsonVariantConst capability : doc["capabilities"].as<JsonArrayConst>()) {
    if (capability == "catalogBulkManifest") supported = true;
  }
  return true;
}

bool BookOrbitCatalogClient::visitCollection(const BookOrbitHomeShelfSource& source, const bool manifest,
                                             const int64_t onlyBook, CollectionVisitor visit, void* context) {
  constexpr int size = 12;
  const char* filterKey = source.kind == BookOrbitHomeShelfKind::COLLECTION ? "&collectionId=" : "&smartScopeId=";
  const std::string params = filterKey + urlEncode(source.id) + (onlyBook ? "&ids=" + std::to_string(onlyBook) : "");
  const std::string base = BOOKORBIT_STORE.getBaseUrl() + "/plugin/catalog/" + (manifest ? "manifest" : "books") +
                           "?format=epub&size=" + std::to_string(size) + params;
  std::string cursor;
  int64_t lastId = 0;
  BookOrbitCollectionPage sequence;
  for (int page = 1;; ++page) {
    JsonDocument filter, doc;
    bookOrbitSetFilter(filter, R"({"page":true,"size":true,"total":true,"hasNext":true,"restartRequired":true,)"
                               R"("nextCursor":true,"manifestVersion":true,"items":[{"id":true}]})");
    if (manifest) {
      auto item = filter["items"][0];
      item["title"] = true;
      item["authors"] = true;
      auto file = item["files"][0];
      for (const char* key : {"id", "format", "devicePath", "downloadVariant", "fileHash", "contentVersion"})
        file[key] = true;
    }
    const auto url = base + (manifest ? std::string("&deviceId=") + BookOrbitSyncClient::deviceId() +
                                            (cursor.empty() ? "" : "&cursor=" + urlEncode(cursor))
                                      : "&page=" + std::to_string(page));
    if (!fetchJson(url, filter, doc) || !doc["items"].is<JsonArray>()) return false;
    const auto items = doc["items"].as<JsonArrayConst>();
    if (manifest) {
      if (!doc["hasNext"].is<bool>() || !doc["restartRequired"].is<bool>() || doc["restartRequired"].as<bool>() ||
          !doc["manifestVersion"].is<const char*>() || items.size() > size)
        return false;
      // The version may change between two pages (a book imported meanwhile): pages follow the
      // immutable book ids, and the server asks for a restart when it needs one.
    } else if (!doc["page"].is<int>() || !doc["size"].is<int>() || !doc["total"].is<int>() ||
               doc["size"].as<int>() > size || !sequence.accept(doc["page"], doc["size"], doc["total"], items.size()) ||
               (!doc["hasNext"].isNull() &&
                (!doc["hasNext"].is<bool>() || doc["hasNext"].as<bool>() == sequence.complete()))) {
      return false;
    }
    for (JsonObjectConst item : items) {
      BookOrbitBookDetail detail;
      detail.id = item["id"] | 0LL;
      if (detail.id <= 0 || (manifest && detail.id <= lastId)) return false;
      lastId = detail.id;
      // BookOrbit ignores ids= next to a SmartScope and lists all of it.
      if (onlyBook && detail.id != onlyBook) continue;
      BookOrbitCatalogFile file;
      if (manifest) {
        detail.title = item["title"] | "";
        detail.author = item["authors"][0] | "";
        for (JsonObjectConst f : item["files"].as<JsonArrayConst>()) {
          if (f["format"] != "epub") continue;
          file.id = f["id"] | 0LL;
          readCatalogDelivery(f, file);
          file.downloadVariant = f["downloadVariant"] | "";
          break;
        }
      }
      if (!visit(detail, file, context)) return false;
    }
    if (!manifest) {
      if (sequence.complete()) return true;
    } else {
      if (!doc["hasNext"].as<bool>()) return doc["nextCursor"].isNull();
      const std::string next = doc["nextCursor"] | "";
      if (items.size() == 0 || next.empty() || next == cursor) return false;
      cursor = next;
    }
  }
}
