#include "AssetDownloadActivity.h"

#include <AppVersion.h>
#include <Epub/hyphenation/LanguageRegistry.h>
#include <I18n.h>
#include <Logging.h>
#include <WiFi.h>
#include <mbedtls/sha256.h>

#include <cstdio>
#include <cstring>

#include "CrossPointState.h"
#include "HyphenationPackStore.h"
#include "SdCardFontSystem.h"
#include "SilentRestart.h"
#include "activities/network/WifiSelectionActivity.h"
#include "components/TouchHeaderBackButton.h"
#include "network/AssetCatalogSignature.h"
#include "network/AssetDownloadTransport.h"
#include "network/HttpDownloader.h"
#include "util/StringUtils.h"

// This fork's release workflows publish its language and hyphenation packs to
// its own GitHub Pages site (scripts/export_pages_language_assets.py); upstream's
// host only carries packs for upstream's key set. CROSSINK_ASSET_BASE_URL still
// overrides it at build time. Catalog data cannot select a host or redirect.
#ifndef ASSET_DOWNLOAD_BASE_URL
#define ASSET_DOWNLOAD_BASE_URL "https://agosez.github.io/CrossInk-Bookorbit/assets/"
#endif
#ifndef ASSET_CATALOG_BASE_URL
#define ASSET_CATALOG_BASE_URL ASSET_DOWNLOAD_BASE_URL
#endif
#ifndef ASSET_DOWNLOAD_REDIRECT_BASE_URL
#define ASSET_DOWNLOAD_REDIRECT_BASE_URL ""
#endif

using AssetDownloadService::Result;
using AssetDownloadService::Status;

uint32_t AssetDownloadActivity::bootPayload(AssetCatalog::Kind kind, uint8_t languageIndex) {
  return (kind == AssetCatalog::Kind::Translation ? 0x100U : 0U) | languageIndex;
}
bool AssetDownloadActivity::validBootPayload(uint32_t payload) {
  // Only a registry index crosses reboot; never an untrusted path or pointer.
  if (payload & 0x100U) return payload < 0x200U && (payload & 0xFFU) > 0 && (payload & 0xFFU) < getLanguageCount();
  return payload < getLanguageEntries().size;
}
AssetDownloadActivity::AssetDownloadActivity(GfxRenderer& renderer, MappedInputManager& input, uint32_t payload)
    : Activity("AssetDownload", renderer, input),
      kind_((payload & 0x100U) ? AssetCatalog::Kind::Translation : AssetCatalog::Kind::Hyphenation),
      wantedIndex_(payload & 0xFFU),
      endpoints_{ASSET_DOWNLOAD_BASE_URL, ASSET_DOWNLOAD_REDIRECT_BASE_URL},
      catalogEndpoints_{ASSET_CATALOG_BASE_URL, ASSET_DOWNLOAD_REDIRECT_BASE_URL} {}
StrId AssetDownloadActivity::title() const {
  return kind_ == AssetCatalog::Kind::Translation ? StrId::STR_DOWNLOAD_LANGUAGES : StrId::STR_HYPHENATION_PACKS;
}
void AssetDownloadActivity::onEnter() {
  Activity::onEnter();
  mappedInput.setReaderTouchscreenOverride(true);
  if (!endpoints_.base[0] || !catalogEndpoints_.base[0]) {
    showError(StrId::STR_ASSET_UNAVAILABLE, Pending::Exit);
    return;
  }
  auto wifi = makeUniqueNoThrow<WifiSelectionActivity>(renderer, mappedInput);
  if (!wifi) {
    LOG_ERR("ASSET", "OOM: Wi-Fi selection");
    showError(StrId::STR_MEMORY_ERROR, Pending::Exit);
    return;
  }
  WiFi.mode(WIFI_STA);
  startActivityForResult(std::move(wifi), [this](const ActivityResult& result) {
    pending_ = result.isCancelled ? Pending::Exit : Pending::Fetch;
  });
}
void AssetDownloadActivity::onExit() {
  // ActivityManager already owns its non-recursive render lock in onExit.
  popup_.clear();
  catalogReady_ = false;
  WiFi.disconnect(false);
  WiFi.mode(WIFI_OFF);
#ifdef SIMULATOR
  // The simulator keeps its full stack and returns Home in-process.
  sdFontSystem.begin(renderer);
#endif
  mappedInput.setReaderTouchscreenOverride(false);
  Activity::onExit();
#ifndef SIMULATOR
  // Cancellation and errors must leave minimal network boot too, restoring
  // normal reader resources and its larger render stack before returning Home.
  silentRestart();
#endif
}
bool AssetDownloadActivity::pollCancel() {
  if (cancelled_) return true;
  mappedInput.update();
  if (mappedInput.isPressed(MappedInputManager::Button::Back) ||
      mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    mappedInput.suppressNextBackRelease();
    cancelled_ = true;
  }
  if (mappedInput.wasHomeGesture() || TouchHeaderBackButton::wasTapped(mappedInput, renderer)) cancelled_ = true;
  // The same popup handles button and touch cancellation during blocking I/O.
  {
    RenderLock lock(*this);
    popup_.handleInput(mappedInput, [this] { requestUpdate(); });
  }
  return cancelled_;
}
AssetDownloadService::Callbacks AssetDownloadActivity::callbacks() {
  return {this, [](void* context) { return static_cast<AssetDownloadActivity*>(context)->pollCancel(); },
          [](void* context, size_t received, size_t total) {
            static_cast<AssetDownloadActivity*>(context)->progress(received, total);
          },
          [](void* context) { static_cast<AssetDownloadActivity*>(context)->verifying(); },
          [](void* context) { static_cast<AssetDownloadActivity*>(context)->payloadStarted(); }};
}
OptionPopup::Note AssetDownloadActivity::busyNote() {
  if (!step_) return OptionPopup::Note(I18N.get(phase_), progress_);
  constexpr uint8_t STEP_COUNT = 3;
  const StrId payloadName = kind_ == AssetCatalog::Kind::Translation ? StrId::STR_LANGUAGE : StrId::STR_ASSET_STEP_PACK;
  const StrId names[STEP_COUNT] = {StrId::STR_ASSET_STEP_CATALOG, StrId::STR_ASSET_STEP_LICENSES, payloadName};
  std::snprintf(stepLabel_, sizeof(stepLabel_), tr(STR_ASSET_STEP_FORMAT), unsigned(step_), unsigned(STEP_COUNT));
  return OptionPopup::Note(stepLabel_, I18N.get(names[step_ - 1]), I18N.get(phase_), progress_);
}
void AssetDownloadActivity::showBusy(StrId phase) {
  {
    RenderLock lock(*this);
    cancelled_ = false;
    busy_ = true;
    phase_ = phase;
    progress_[0] = 0;
    lastProgressAt_ = 0;
    const StrId options[] = {StrId::STR_CANCEL};
    popup_.show(title(), options, 1, 0, [this](int) { cancelled_ = true; }, busyNote());
    popup_.setCancelCallback([this] { cancelled_ = true; });
  }
  requestUpdateAndWait();
}
void AssetDownloadActivity::payloadStarted() {
  // Replace the companion popup outside its callbacks; keep cancellation available.
  const bool wasCancelled = cancelled_;
  step_ = 3;
  showBusy(StrId::STR_DOWNLOADING);
  cancelled_ = wasCancelled;
}
void AssetDownloadActivity::progress(size_t received, size_t total) {
  if (phase_ == StrId::STR_ASSET_VERIFYING) {
    const bool wasCancelled = cancelled_;
    showBusy(StrId::STR_DOWNLOADING);
    cancelled_ = wasCancelled;
  }
  const uint32_t now = millis();
  if (lastProgressAt_ && now - lastProgressAt_ < 750 && received != total) return;
  lastProgressAt_ = now;
  {
    RenderLock lock(*this);
    char done[16];
    StringUtils::formatByteSize(received, done, sizeof(done));
    if (total) {
      char size[16];
      StringUtils::formatByteSize(total, size, sizeof(size));
      const unsigned percent = unsigned((uint64_t(received) * 100) / total);
      std::snprintf(progress_, sizeof(progress_), "%u%%  %s / %s", percent, done, size);
    } else {
      std::snprintf(progress_, sizeof(progress_), "%s", done);
    }
  }
  requestUpdate(true);
}
void AssetDownloadActivity::verifying() {
  // Replace the popup outside its callbacks; keep cancellation available.
  const bool wasCancelled = cancelled_;
  showBusy(StrId::STR_ASSET_VERIFYING);
  cancelled_ = wasCancelled;
}
void AssetDownloadActivity::showError(StrId error, Pending next) {
  RenderLock lock(*this);
#ifdef SIMULATOR
  simulatorLastError_ = error;
#endif
  busy_ = false;
  const bool retry = next == Pending::Fetch || next == Pending::Install;
  const bool decision = retry || next == Pending::Restart;
  const StrId options[] = {decision ? StrId::STR_CANCEL : StrId::STR_OK, retry ? StrId::STR_RETRY : StrId::STR_OK};
  const Pending cancelledNext = Pending::Exit;
  popup_.show(
      next == Pending::Restart ? error : title(), options, decision ? 2 : 1, 0,
      [this, next, decision, cancelledNext](int index) { pending_ = decision && index == 0 ? cancelledNext : next; },
      next == Pending::Restart
          ? OptionPopup::Note(tr(STR_ASSET_USE), tr(STR_HYPHENATION_APPLY_HINT))
          : OptionPopup::Note(error == StrId::STR_ASSET_CURRENT ? tr(STR_INSTALLED) : tr(STR_DOWNLOAD),
                              I18N.get(error)));
  popup_.setCancelCallback([this, next, decision, cancelledNext] { pending_ = decision ? cancelledNext : next; });
  requestUpdate();
}
bool AssetDownloadActivity::verifySignature(const char* catalogRelative, const uint8_t (&digest)[32],
                                            AssetCatalog::Metadata& catalog, bool& incompatible) {
  char relative[AssetCatalog::MAX_CATALOG_PATH + sizeof(AssetCatalogSignature::SUFFIX)];
  const int n = std::snprintf(relative, sizeof(relative), "%s%s", catalogRelative, AssetCatalogSignature::SUFFIX);
  if (n <= 0 || static_cast<size_t>(n) >= sizeof(relative) ||
      !AssetDownloadService::buildUrl(catalogEndpoints_, relative, url_, sizeof(url_)))
    return false;
  // Short-lived and larger than the preferred stack budget.
  auto text = makeUniqueNoThrow<char[]>(AssetCatalogSignature::MAX_ENVELOPE_BYTES);
  if (!text) {
    LOG_ERR("ASSET", "OOM: catalog signature");
    return false;
  }
  // cppcheck 2.11 types unique_ptr<char[]>::get() as void* and flags the offset below.
  char* const buffer = text.get();
  size_t length = 0;
  HttpDownloader::DownloadOptions options;
  options.maxBytes = AssetCatalogSignature::MAX_ENVELOPE_BYTES;
  options.maxRedirects = 2;
  options.allowUrl = AssetDownloadService::allowUrl;
  options.urlContext = &catalogEndpoints_;
  options.transport = AssetDownloadService::transport();
  options.shouldCancel = [this] { return pollCancel(); };
  const auto result = HttpDownloader::streamUrl(
      url_,
      [buffer, &length](const uint8_t* bytes, size_t count) {
        if (count > AssetCatalogSignature::MAX_ENVELOPE_BYTES - length) return false;
        std::memcpy(buffer + length, bytes, count);
        length += count;
        return true;
      },
      nullptr, "", "", options);
  if (result != HttpDownloader::OK) {
    LOG_ERR("ASSET", "Catalog signature unavailable: error=%d", static_cast<int>(result));
    return false;
  }
  AssetCatalogSignature::Envelope envelope;
  const char* error = AssetCatalogSignature::verify(text.get(), length, kind_, envelope);
  char catalogHash[65];
  for (size_t i = 0; i < sizeof(digest); ++i) std::snprintf(catalogHash + 2 * i, 3, "%02x", digest[i]);
  if (!error && std::strcmp(envelope.catalog, catalogHash) != 0) error = "catalog does not match its signature";
  if (error) {
    LOG_ERR("ASSET", "Catalog rejected: %s", error);
    incompatible = true;
    return false;
  }
  // verify() has checked both fields' form already.
  return AssetCatalogSignature::decodeDigest(envelope.notices, catalog.noticesSha256) &&
         AssetCatalogSignature::decodeDigest(envelope.sources, catalog.sourcesSha256);
}
void AssetDownloadActivity::fetch() {
  catalogReady_ = false;
  selection_.entry.bytes = 0;
  step_ = 1;
  showBusy();
  // Parsing needs the full catalog, but TLS transfers only need one selection.
  // Keep this >12 KiB allocation off the task stack and release it before licenses.
  auto catalog = makeUniqueNoThrow<AssetCatalog::Catalog>();
  if (!catalog) {
    LOG_ERR("ASSET", "OOM: %u byte catalog", unsigned(sizeof(AssetCatalog::Catalog)));
    showError(StrId::STR_MEMORY_ERROR, Pending::Exit);
    return;
  }
  AssetCatalog::Options parserOptions;
  parserOptions.expectedKind = kind_;
  parserOptions.expectedChannel = AssetDownloadService::channelForVersion(AppVersion::version());
  parserOptions.expectedSource = I18n::sourceContract();
  parserOptions.expectedKeyset = I18n::keysetContract();
  parserOptions.supportedTranslation = [](const char* code, void*) { return I18n::supportedDownload(code); };
  // Only the language chosen before the restart is installed.
  const bool translation = kind_ == AssetCatalog::Kind::Translation;
  const auto languages = getLanguageEntries();
  const char* wanted = translation
                           ? (wantedIndex_ < getLanguageCount() ? LANGUAGE_CODES[wantedIndex_] : nullptr)
                           : (wantedIndex_ < languages.size ? languages.data[wantedIndex_].primaryTag : nullptr);
  if (!translation) {
    static_assert(SUPPLEMENTAL_HYPHENATION_LANGUAGE_COUNT == AssetCatalog::MAX_SUPPLEMENTAL_HYPHENATION_ENTRIES);
    parserOptions.hyphenationCatalog = isSupplementalHyphenationCode(wanted)
                                           ? AssetCatalog::HyphenationCatalog::Supplemental
                                           : AssetCatalog::HyphenationCatalog::Extended;
    parserOptions.supportedSupplementalHyphenation = isSupplementalHyphenationCode;
  }

  bool incompatible = false;
  bool oom = false;
  HttpRequestDiagnostics diagnostics;
  // The path and digest of the catalog fetched last, for its signature check.
  char relative[AssetCatalog::MAX_CATALOG_PATH];
  uint8_t digest[32] = {};
  const auto fetchCatalog = [&]() {
    // Parser scratch is larger than the preferred stack budget. Retry only
    // after the first parser is destroyed, and reuse the same catalog buffer.
    auto parser = makeUniqueNoThrow<AssetCatalog::Parser>(*catalog, parserOptions);
    if (!parser) {
      LOG_ERR("ASSET", "OOM: catalog parser");
      oom = true;
      return false;
    }
    if (!AssetCatalog::catalogPath(parserOptions, relative, sizeof(relative)) ||
        !AssetDownloadService::buildUrl(catalogEndpoints_, relative, url_, sizeof(url_))) {
      LOG_ERR("ASSET", "Catalog path rejected");
      return false;
    }
    mbedtls_sha256_context hash;
    mbedtls_sha256_init(&hash);
    bool hashed = mbedtls_sha256_starts(&hash, 0) == 0;
    LOG_DBG("ASSET", "Fetching catalog: %s", url_);
    HttpDownloader::DownloadOptions options;
    options.httpReceiveBufferSize = 1024;
    options.maxBytes = AssetCatalog::MAX_CATALOG_BYTES;
    options.maxRedirects = 2;
    options.allowUrl = AssetDownloadService::allowUrl;
    options.urlContext = &catalogEndpoints_;
    options.transport = AssetDownloadService::transport();
    options.shouldCancel = [this] { return pollCancel(); };
    const auto result = HttpDownloader::streamUrl(
        url_,
        [&parser, &hash, &hashed](const uint8_t* bytes, size_t count) {
          hashed = hashed && mbedtls_sha256_update(&hash, bytes, count) == 0;
          return parser->feed(reinterpret_cast<const char*>(bytes), count);
        },
        [this](size_t received, size_t total) { progress(received, total); }, "", "", options, &diagnostics);
    hashed = hashed && mbedtls_sha256_finish(&hash, digest) == 0;
    mbedtls_sha256_free(&hash);
    const bool valid = result == HttpDownloader::OK && parser->finish();
    incompatible = parser->error() != nullptr;
    if (!valid) LOG_ERR("ASSET", "Catalog rejected: %s", incompatible ? parser->error() : "transport");
    if (valid && !hashed) LOG_ERR("ASSET", "Catalog digest failed");
    return valid && hashed;
  };

  bool valid = fetchCatalog();
  if (!valid && !cancelled_ && !incompatible &&
      AssetCatalog::canFallbackHyphenationCatalog(parserOptions, diagnostics.status, wanted)) {
    LOG_INF("ASSET", "Hyphenation catalog not found; trying compatibility catalog for %s", wanted);
    parserOptions.hyphenationCatalog =
        parserOptions.hyphenationCatalog == AssetCatalog::HyphenationCatalog::Supplemental
            ? AssetCatalog::HyphenationCatalog::Finnish
            : AssetCatalog::HyphenationCatalog::Legacy;
    valid = fetchCatalog();
  }
  // Nothing in the catalog is trusted until its signature holds.
  if (valid && !cancelled_) valid = verifySignature(relative, digest, *catalog, incompatible);
  busy_ = false;
  if (cancelled_) {
    pending_ = Pending::Exit;
    return;
  }
  if (!valid) {
    const StrId error = oom            ? StrId::STR_MEMORY_ERROR
                        : incompatible ? StrId::STR_ASSET_CATALOG_INVALID
                                       : StrId::STR_DOWNLOAD_FAILED;
    showError(error, oom ? Pending::Exit : Pending::Fetch);
    return;
  }
  if (!catalog->count) {
    showError(StrId::STR_ASSET_UNAVAILABLE, Pending::Exit);
    return;
  }
  size_t i = 0;
  while (wanted && i < catalog->count && std::strcmp(wanted, catalog->entries[i].code)) ++i;
  if (!wanted || i == catalog->count) {
    showError(StrId::STR_ASSET_UNAVAILABLE, Pending::Exit);
    return;
  }
  static_cast<AssetCatalog::Metadata&>(selection_) = *catalog;
  selection_.entry = catalog->entries[i];
  catalogReady_ = true;
  catalog.reset();
  LOG_DBG("ASSET", "Selected %s; released catalog: heap free=%u maxAlloc=%u", selection_.entry.code, ESP.getFreeHeap(),
          ESP.getMaxAllocHeap());
  pending_ = Pending::Install;
}
void AssetDownloadActivity::confirmOverwrite() {
  RenderLock lock(*this);
  const StrId options[] = {StrId::STR_CANCEL, StrId::STR_DOWNLOAD};
  popup_.show(
      title(), options, 2, 0,
      [this](int index) {
        overwriteApproved_ = index == 1;
        pending_ = index == 1 ? Pending::Download : Pending::Exit;
      },
      OptionPopup::Note(tr(STR_DOWNLOAD), tr(STR_ASSET_OVERWRITE_HINT)));
  popup_.setCancelCallback([this] { pending_ = Pending::Exit; });
  requestUpdate();
}
void AssetDownloadActivity::installSelected() {
  step_ = 0;  // Local SD check only; no transfer.
  showBusy(StrId::STR_ASSET_VERIFYING);
  const auto result = AssetDownloadService::discover(kind_, selection_.entry, source_, callbacks());
  busy_ = false;
  if (cancelled_) {
    pending_ = Pending::Exit;
    return;
  }
  if (result != Result::Ok) {
    LOG_ERR("ASSET", "Pre-download SD check failed: code=%s result=%s", selection_.entry.code,
            AssetDownloadService::resultName(result));
    showError(result == Result::Collision ? StrId::STR_LANGUAGE_DUPLICATE : StrId::STR_LANGUAGE_IO_ERROR,
              Pending::Install);
    return;
  }
  overwriteApproved_ = false;
  pending_ = source_.status == Status::Current && !source_.recoveryPending                 ? Pending::Activate
             : (source_.status == Status::Different || source_.status == Status::FileOnSd) ? Pending::Overwrite
                                                                                           : Pending::Download;
}
void AssetDownloadActivity::download() {
  step_ = 2;  // Companion indexes and files; payloadStarted() advances to the payload.
  showBusy(StrId::STR_DOWNLOADING);
  const auto result =
      AssetDownloadService::download(selection_, selection_.entry, endpoints_, overwriteApproved_, callbacks());
  busy_ = false;
  overwriteApproved_ = false;
  if (result == Result::Cancelled) {
    pending_ = Pending::Exit;
    return;
  }
  if (result == Result::OverwriteRequired) {
    pending_ = Pending::Overwrite;
    return;
  }
  if (result != Result::Ok) {
    LOG_ERR("ASSET", "Download: %s", AssetDownloadService::resultName(result));
    showError(result == Result::Collision ? StrId::STR_LANGUAGE_DUPLICATE : StrId::STR_DOWNLOAD_FAILED,
              Pending::Install);
    return;
  }
  pending_ = Pending::Activate;  // Install flow: no separate activation choice.
}
void AssetDownloadActivity::activate() {
  if (restartRequired_) {
    showError(StrId::STR_LANGUAGE_SAVE_FAILED, Pending::Restart);
    return;
  }
  // Recheck the local source before activation; download never selects it.
  step_ = 0;
  showBusy(StrId::STR_ASSET_VERIFYING);
  const auto& entry = selection_.entry;
  const auto found = AssetDownloadService::discover(kind_, entry, source_, callbacks());
  busy_ = false;
  if (cancelled_) {
    pending_ = Pending::Exit;
    return;
  }
  if (found != Result::Ok || source_.status == Status::Missing || source_.status == Status::Collision) {
    showError(StrId::STR_LANGUAGE_FILE_INVALID, Pending::Install);
    return;
  }
  // Clear navigation-only resume state, preserving the book and reading progress.
  APP_STATE.pendingOverlayResume.clear();
  if (!APP_STATE.saveToFile()) {
    showError(StrId::STR_LANGUAGE_SAVE_FAILED, Pending::Install);
    return;
  }
  RenderLock lock(*this);
  popup_.clear();
  GUI.drawPopup(renderer, tr(STR_ASSET_INSTALLING));
  if (kind_ == AssetCatalog::Kind::Hyphenation) {
    const auto result = HyphenationPackStore::install(entry.code);
    if (result == hyphenation_pack::Result::Ok) {
      silentRestart();
      return;
    }
    if (result == hyphenation_pack::Result::Unchanged) {
      lock.unlock();
      showError(StrId::STR_ASSET_CURRENT, Pending::Exit);
      return;
    }
    LOG_ERR("ASSET", "Activation: %s", hyphenation_pack::resultName(result));
  } else {
    // Same prepare/save/rollback contract as Settings' offline language picker.
    language_cache::Installed installed;
    const auto result = I18N.prepare(source_.path, installed);
    if (result == language_cache::Result::Unchanged) {
      lock.unlock();
      showError(StrId::STR_ASSET_CURRENT, Pending::Exit);
      return;
    }
    if (result == language_cache::Result::Ok) {
      restartRequired_ = true;
      char previousCode[sizeof(SETTINGS.languageCode)];
      std::strcpy(previousCode, SETTINGS.languageCode);
      const auto previousGeneration = SETTINGS.languageCacheGeneration;
      std::strcpy(SETTINGS.languageCode, installed.metadata.code);
      SETTINGS.languageCacheGeneration = installed.generation;
      if (SETTINGS.saveToFile()) {
        silentRestart();
        return;
      }
      std::strcpy(SETTINGS.languageCode, previousCode);
      SETTINGS.languageCacheGeneration = previousGeneration;
      LOG_ERR("ASSET", "Cannot save language selection");
    } else
      LOG_ERR("ASSET", "Activation: %s", language_cache::resultName(result));
  }
  lock.unlock();
  showError(restartRequired_                           ? StrId::STR_LANGUAGE_SAVE_FAILED
            : kind_ == AssetCatalog::Kind::Hyphenation ? StrId::STR_HYPHENATION_FAILED
                                                       : StrId::STR_LANGUAGE_INSTALL_FAILED,
            restartRequired_ ? Pending::Restart : Pending::Install);
}
void AssetDownloadActivity::loop() {
  const auto pending = pending_;
  pending_ = Pending::None;
  switch (pending) {
    case Pending::Fetch:
      fetch();
      return;
    case Pending::Download:
      download();
      return;
    case Pending::Overwrite:
      confirmOverwrite();
      return;
    case Pending::Install:
      installSelected();
      return;
    case Pending::Activate:
      activate();
      return;
    case Pending::Restart: {
      RenderLock lock(*this);
      silentRestart();
      return;
    }
    case Pending::Exit:
      onGoHome();
      return;
    case Pending::None:
      break;
  }
  {
    RenderLock lock(*this);
    popup_.handleInput(mappedInput, [this] { requestUpdate(); });
  }
}
void AssetDownloadActivity::render(RenderLock&&) {
  renderer.clearScreen();
  TouchHeaderBackButton::drawCompact(renderer, I18N.get(title()));
  if (popup_.isActive()) popup_.processRender(renderer, mappedInput);
}
