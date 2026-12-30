#include "BookOrbitCollectionSyncActivity.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>

#include <algorithm>
#include <cstdio>

#include "MappedInputManager.h"
#include "SdCardFontSystem.h"
#include "SilentRestart.h"
#include "activities/network/WifiSelectionActivity.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "network/SavedWifiConnect.h"

namespace {
constexpr unsigned long MESSAGE_MS = 2500;
// Each repaint is an e-ink refresh the sync waits for: books already current are only named
// every few seconds.
constexpr unsigned long CHECK_REPAINT_MS = 2000;
constexpr int PROGRESS_BAR_HEIGHT = 16;

using BookOrbitCollections::Action;
using BookOrbitCollections::Result;

const char* resultText(const Result result) {
  switch (result) {
    case Result::Failed:
      return tr(STR_SYNC_FAILED_MSG);
    case Result::BookFailed:
      return tr(STR_DOWNLOAD_FAILED);
    case Result::Cancelled:
      return tr(STR_NEARBY_TRANSFER_CANCELLED);
    case Result::Full:
      return tr(STR_SD_CARD_FULL);
    case Result::Conflict:
      return tr(STR_NEARBY_TRANSFER_REPLACE_FAILED);
    case Result::Protected:
      return tr(STR_COLLECTION_SYNC_PROTECTED);
    case Result::Unavailable:
      return tr(STR_UNAVAILABLE);
    case Result::Complete:
      return "";
  }
  return "";
}
}  // namespace

void BookOrbitCollectionSyncActivity::onEnter() {
  Activity::onEnter();
  // The network boot's onEnter() can run inside setup(): Wi-Fi waits for the first loop().
  startPending = !insideSync;
  syncPending = insideSync;
  requestUpdate();
}

void BookOrbitCollectionSyncActivity::connect() {
  sdFontSystem.releaseLoadedFont(renderer);
  startActivityForResult(std::make_unique<WifiSelectionActivity>(renderer, mappedInput),
                         [this](const ActivityResult& result) {
                           if (result.isCancelled) {
                             land();
                             return;
                           }
                           // Out of this callback: the TLS sessions belong on loop()'s stack.
                           syncPending = true;
                         });
}

void BookOrbitCollectionSyncActivity::land() {
  if (insideSync) {
    ActivityResult result;
    result.isCancelled = cancelled;
    setResult(std::move(result));
    finish();
    return;
  }
  if (returnToReader) {
    silentRestartToReader();
  } else {
    silentRestart();
  }
}

void BookOrbitCollectionSyncActivity::showStep(const State step) {
  state = step;
  if (requestUpdateAndWait() != RequestUpdateResult::Rendered) {
    LOG_ERR("Collections", "Sync step %d could not be shown", static_cast<int>(step));
  }
}

bool BookOrbitCollectionSyncActivity::cancelRequested() {
  if (!cancelled) {
    mappedInput.update();
    cancelled = mappedInput.isPressed(MappedInputManager::Button::Back) ||
                mappedInput.wasReleased(MappedInputManager::Button::Back) ||
                TouchHeaderBackButton::wasTapped(mappedInput, renderer);
  }
  return cancelled;
}

void BookOrbitCollectionSyncActivity::reportProgress(const size_t downloaded, const size_t total, const bool redraw) {
  if (!redraw) return;
  {
    RenderLock lock(*this);
    transferDone = downloaded;
    transferTotal = total;
  }
  requestUpdate(true);
}

void BookOrbitCollectionSyncActivity::collectionProgress(const char* source, const size_t number, const size_t total,
                                                         const Action step, const char* title,
                                                         const BookOrbitCollections::BookPosition book) {
  if (step == Action::Checking && action == step && number == sourceNumber && *title && !detail.empty() &&
      millis() - paintedAt < CHECK_REPAINT_MS) {
    return;
  }
  {
    RenderLock lock(*this);
    char count[32];
    if (number) {
      snprintf(count, sizeof(count), " (%u/%u)", static_cast<unsigned>(number), static_cast<unsigned>(total));
      heading = source;
      heading += count;
    } else {
      heading = tr(STR_BOOKORBIT_SYNC_COLLECTIONS);
    }
    detail = step == Action::Removing ? tr(STR_DELETE) : "";
    if (!detail.empty()) detail += " · ";
    detail += *title ? title : tr(STR_CHECKING_FOR_UPDATES);
    if (book.current) {
      snprintf(count, sizeof(count), " %u/%u", static_cast<unsigned>(book.current), static_cast<unsigned>(book.total));
      // The title gives way, not the count after it.
      auto& theme = UITheme::getInstance();
      const int width =
          theme.getScreenSafeArea(renderer, true, false).width - 2 * theme.getMetrics().contentSidePadding;
      const int titleWidth = width - renderer.getTextWidth(UI_10_FONT_ID, count);
      if (renderer.getTextWidth(UI_10_FONT_ID, detail.c_str()) > titleWidth) {
        detail = renderer.truncatedText(UI_10_FONT_ID, detail.c_str(), titleWidth);
      }
      detail += count;
    }
    action = step;
    sourceNumber = *title ? number : 0;
    transferDone = transferTotal = 0;
  }
  LOG_DBG("Collections", "%s %s", heading.c_str(), detail.c_str());
  showStep(State::Syncing);
  paintedAt = millis();
}

void BookOrbitCollectionSyncActivity::runSync() {
  sdFontSystem.releaseForNetwork(renderer);
  showStep(State::Syncing);
  const auto summary = BookOrbitCollections::run(*this);
  if (!insideSync) SavedWifiConnect::disconnect();

  char line[96];
  snprintf(line, sizeof(line), tr(STR_COLLECTION_SYNC_RESULT_FORMAT), summary.downloaded, summary.removed,
           summary.deferred);
  const bool upToDate = summary.result == Result::Complete && summary.sourcesChecked && !summary.downloaded &&
                        !summary.removed && !summary.deferred;
  {
    RenderLock lock(*this);
    summaryLines[0] = upToDate ? tr(STR_ALREADY_SYNCED) : line;
    summaryLines[1] = resultText(summary.result);
    if (!summary.subject.empty()) summaryLines[1] += ": " + summary.subject;
  }
  LOG_INF("Collections", "%s %s", summaryLines[0].c_str(), summaryLines[1].c_str());
  LOG_INF("Collections", "Collection sync over (free=%u maxAlloc=%u)", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
  // With nothing to say, or no one waiting for it, the sync it is part of goes on.
  if (insideSync && (upToDate || cancelled)) {
    land();
    return;
  }
  showStep(State::Summary);
  shownAt = millis();
}

void BookOrbitCollectionSyncActivity::loop() {
  if (startPending) {
    startPending = false;
    if (networkBoot) {
      connect();
    } else if (!silentRestartToNetwork(NetworkBootTarget::BOOKORBIT_COLLECTION_SYNC,
                                       returnToReader ? BOOKORBIT_COLLECTION_SYNC_PAYLOAD_RETURN_TO_READER : 0)) {
      showStep(State::Failed);
      shownAt = millis();
    }
    return;
  }
  if (syncPending) {
    syncPending = false;
    runSync();
    return;
  }
  if ((state == State::Summary || state == State::Failed) && millis() - shownAt >= MESSAGE_MS) land();
}

void BookOrbitCollectionSyncActivity::render(RenderLock&&) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect screen = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  const Rect text{screen.x + metrics.contentSidePadding, screen.y,
                  std::max(1, screen.width - metrics.contentSidePadding * 2), screen.height};
  const int gap = metrics.verticalSpacing;
  const int lineHeight = renderer.getLineHeight(UI_10_FONT_ID);
  renderer.clearScreen();
  if (state == State::Syncing && mappedInput.hasTouchHardware()) {
    TouchHeaderBackButton::draw(renderer, TouchHeaderBackButton::headerRect(renderer, mappedInput),
                                tr(STR_BOOKORBIT_SYNC_COLLECTIONS), false);
  } else {
    GUI.drawHeader(renderer, Rect{screen.x, screen.y + metrics.topPadding, screen.width, metrics.headerHeight},
                   tr(STR_BOOKORBIT_SYNC_COLLECTIONS));
  }
  int y = screen.y + screen.height / 2 - 40;
  switch (state) {
    case State::Connecting:
      UITheme::drawCenteredText(renderer, screen, UI_10_FONT_ID, y, tr(STR_LOADING), true, EpdFontFamily::BOLD);
      break;
    case State::Failed:
      UITheme::drawCenteredText(renderer, screen, UI_10_FONT_ID, y, tr(STR_SYNC_FAILED_MSG), true, EpdFontFamily::BOLD);
      break;
    case State::Summary:
      for (const std::string& line : summaryLines) {
        if (line.empty()) continue;
        y += UITheme::drawCenteredWrappedText(renderer, text, UI_10_FONT_ID, y, line.c_str(), 3) + gap;
      }
      break;
    case State::Syncing: {
      // Fixed places for the collection, the book and the bar, whatever each one's length:
      // nothing jumps from one book to the next.
      const char* status = heading.empty() ? tr(STR_CHECKING_FOR_UPDATES) : heading.c_str();
      UITheme::drawCenteredWrappedTextAtCenter(renderer, text, UI_10_FONT_ID, y, status, 3, true, EpdFontFamily::BOLD);
      y += 2 * lineHeight + gap;
      const int detailLines = action == Action::Transferring ? 1 : 2;
      UITheme::drawCenteredWrappedText(renderer, text, UI_10_FONT_ID, y, detail.c_str(), detailLines);
      y += detailLines * lineHeight + gap;
      if (transferTotal > 0) {
        // The bar writes its own percentage under itself.
        const int barWidth = screen.width / 2;
        GUI.drawProgressBar(renderer, Rect{screen.x + (screen.width - barWidth) / 2, y, barWidth, PROGRESS_BAR_HEIGHT},
                            transferDone, transferTotal);
      }
      if (!mappedInput.hasTouchHardware()) {
        const auto labels = mappedInput.mapLabels(tr(STR_CANCEL), "", "", "");
        GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
      }
      break;
    }
  }
  renderer.displayBuffer();
}
