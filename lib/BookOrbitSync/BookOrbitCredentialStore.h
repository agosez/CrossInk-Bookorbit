#pragma once
#include <ArduinoJson.h>
#include <PersistableStore.h>

#include <string>

#include "BookOrbitHomeShelfSource.h"
#include "BookOrbitSleepSyncRepeat.h"

/**
 * Singleton class for storing BookOrbit sync credentials on the SD card.
 * Passwords are XOR-obfuscated with the device's unique hardware MAC address
 * and base64-encoded before writing to JSON (not cryptographically secure,
 * but prevents casual reading and ties credentials to the specific device).
 *
 * BookOrbit is self-hosted only (no public default server), and always
 * identifies documents by the binary partial-MD5 hash (see KOReaderDocumentId),
 * so unlike KOReaderCredentialStore there is no document matching method to store.
 *
 * Like KOReaderCredentialStore, it loads on first use rather than at boot: every accessor
 * and mutator calls ensureLoaded(), so a resume straight into a book skips the SD read.
 */
// Mirrors KOReaderSyncBehavior; declared here so this fork-owned store does
// not pull upstream's KOReader headers in.
enum class BookOrbitSyncBehavior : uint8_t {
  ASK_EVERY_TIME = 0,  // Always show the apply/upload choice screen.
  SMART = 1,           // Auto-resolve when progress order and sync dates agree.
};

class BookOrbitCredentialStore : public PersistableStore<BookOrbitCredentialStore> {
 public:
  // The Library page's shelves, top then bottom.
  static constexpr int HOME_SHELF_COUNT = 2;

 private:
  std::string username;
  std::string password;
  std::string serverUrl;
  std::string downloadFolder;  // catalog download folder, normalized ("" = SD root)
  std::string cfClientId;      // Cloudflare Access service token, Client ID half
  std::string cfClientSecret;  // Cloudflare Access service token, Client Secret half
  BookOrbitSyncBehavior syncBehavior = BookOrbitSyncBehavior::ASK_EVERY_TIME;
  bool syncOnSleep = false;
  bool autoDownload = false;  // Download Missing Books, in the sleep sync
  // Sync While Asleep: hours between the sleep syncs of one long sleep, 0 Off.
  uint8_t sleepSyncRepeatHours = BookOrbitSleepSyncRepeat::DEFAULT_HOURS;
  // Discover over Recently Added, the Library page before shelves could be chosen.
  BookOrbitHomeShelfSource homeShelves[HOME_SHELF_COUNT] = {
      {BookOrbitHomeShelfKind::DISCOVER, {}, {}},
      {homeShelfKindOnThisBoard(BookOrbitHomeShelfKind::RECENTLY_ADDED), {}, {}}};

  BookOrbitCredentialStore() = default;
  ~BookOrbitCredentialStore() = default;

  friend class PersistableStore<BookOrbitCredentialStore>;

 public:
  static const char* getFilePath() { return "/.crosspoint/bookorbit.json"; }
  void toJson(JsonDocument& doc) const;
  bool fromJson(JsonVariantConst doc);

  // Credential management
  void setCredentials(const std::string& user, const std::string& pass);
  const std::string& getUsername() const {
    ensureLoaded();
    return username;
  }
  const std::string& getPassword() const {
    ensureLoaded();
    return password;
  }

  // Get MD5 hash of password for API authentication (BookOrbit's kosync-compatible "userkey")
  std::string getMd5Password() const;

  // Check if credentials and a server address are set
  bool hasCredentials() const;

  void setSyncBehavior(BookOrbitSyncBehavior behavior) {
    ensureLoaded();
    syncBehavior = behavior;
  }
  BookOrbitSyncBehavior getSyncBehavior() const {
    ensureLoaded();
    return syncBehavior;
  }

  // Sync the last opened book behind the sleep screen each time the device sleeps.
  void setSyncOnSleep(const bool enabled) {
    ensureLoaded();
    syncOnSleep = enabled;
  }
  bool getSyncOnSleep() const {
    ensureLoaded();
    return syncOnSleep;
  }

  // Download Missing Books: each sleep sync downloads the library's EPUBs not on the card.
  void setAutoDownload(const bool enabled) {
    ensureLoaded();
    autoDownload = enabled;
  }
  bool getAutoDownload() const {
    ensureLoaded();
    return autoDownload;
  }

  // Sync While Asleep: after a sleep sync, wake every so many hours to run it again (0 Off).
  void setSleepSyncRepeatHours(const uint8_t hours) {
    ensureLoaded();
    sleepSyncRepeatHours = BookOrbitSleepSyncRepeat::sanitizeHours(hours);
  }
  uint8_t getSleepSyncRepeatHours() const {
    ensureLoaded();
    return sleepSyncRepeatHours;
  }

  // What a Library page shelf lists: index 0 is the top shelf. The Home snapshot only
  // follows at its next sync.
  const BookOrbitHomeShelfSource& getHomeShelf(const int index) const {
    ensureLoaded();
    return homeShelves[index];
  }
  void setHomeShelf(const int index, const BookOrbitHomeShelfSource& source) {
    ensureLoaded();
    homeShelves[index] = source;
  }

  // Catalog download folder. Callers must pass a normalized value: "" for the SD
  // root, otherwise "/Folder" with a leading and no trailing slash, so paths can
  // be built as folder + "/file.epub" without special-casing the root.
  void setDownloadFolder(const std::string& folder) {
    ensureLoaded();
    downloadFolder = folder;
  }
  const std::string& getDownloadFolder() const {
    ensureLoaded();
    return downloadFolder;
  }

  // Clear credentials
  void clearCredentials();

  // Cloudflare Access service token, for a server published behind a Cloudflare tunnel.
  // Both halves are stored trimmed. The web settings never show the secret back, so it
  // cannot be blanked there on its own: emptying the Client ID is what forgets the token.
  void setCfClientId(const std::string& clientId);
  void setCfClientSecret(const std::string& clientSecret);
  const std::string& getCfClientId() const {
    ensureLoaded();
    return cfClientId;
  }
  const std::string& getCfClientSecret() const {
    ensureLoaded();
    return cfClientSecret;
  }
  // True when the token goes out with requests to the configured server: both halves are
  // set and the server is reached over https. A Cloudflare tunnel always is, and the
  // secret must not travel in clear to a plain http address.
  bool sendsCfAccessToken() const;

  // Server URL management
  void setServerUrl(const std::string& url);
  const std::string& getServerUrl() const {
    ensureLoaded();
    return serverUrl;
  }

  // Get base URL for API calls: normalized server URL + BookOrbit's kosync-compatible API prefix.
  // Empty when no server URL has been configured (BookOrbit has no public default server).
  std::string getBaseUrl() const;
};

// Helper macro to access credential store
#define BOOKORBIT_STORE BookOrbitCredentialStore::getInstance()
