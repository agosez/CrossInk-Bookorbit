#include "BookOrbitSyncScreens.h"

#include <GfxRenderer.h>
#include <I18n.h>

#include <cstdio>

#include "components/ProgressSyncComparison.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace BookOrbitSyncScreens {

void drawStatus(const GfxRenderer& renderer, const Rect& screen, const ThemeMetrics& metrics, const int top,
                const char* status, const std::string (&summaryLines)[2], const size_t progressDone,
                const size_t progressTotal) {
  UITheme::drawCenteredText(renderer, screen, UI_10_FONT_ID, top, status, true, EpdFontFamily::BOLD);
  const int lineHeight = renderer.getLineHeight(UI_10_FONT_ID);
  const int lineWidth = screen.width - metrics.contentSidePadding * 2;
  int lineY = top;
  for (const std::string& line : summaryLines) {
    if (line.empty()) continue;
    for (const auto& wrapped : renderer.wrappedText(UI_10_FONT_ID, line.c_str(), lineWidth, 3)) {
      lineY += lineHeight + metrics.verticalSpacing;
      UITheme::drawCenteredText(renderer, screen, UI_10_FONT_ID, lineY, wrapped.c_str());
    }
  }
  if (progressTotal > 0) {
    char counts[32];
    snprintf(counts, sizeof(counts), "%u / %u", (unsigned)progressDone, (unsigned)progressTotal);
    UITheme::drawCenteredText(renderer, screen, UI_10_FONT_ID, top + lineHeight + metrics.verticalSpacing, counts);
    const int barWidth = screen.width / 2;
    const int barY = top + 2 * (lineHeight + metrics.verticalSpacing);
    GUI.drawProgressBar(renderer, Rect{screen.x + (screen.width - barWidth) / 2, barY, barWidth, 16}, progressDone,
                        progressTotal);
  }
}

void drawUpdateOffer(const GfxRenderer& renderer, const Rect& screen, const ThemeMetrics& metrics, const int top,
                     const bool withButtons) {
  UITheme::drawCenteredText(renderer, screen, UI_10_FONT_ID, top, tr(STR_BOOKORBIT_COPY_OUTDATED), true,
                            EpdFontFamily::BOLD);
  const int lineHeight = renderer.getLineHeight(UI_10_FONT_ID);
  int lineY = top;
  for (const auto& line : renderer.wrappedText(UI_10_FONT_ID, tr(STR_BOOKORBIT_COPY_OUTDATED_HINT),
                                               screen.width - metrics.contentSidePadding * 2, 3)) {
    lineY += lineHeight + metrics.verticalSpacing;
    UITheme::drawCenteredText(renderer, screen, UI_10_FONT_ID, lineY, line.c_str());
  }
  if (withButtons) {
    const auto actions = ProgressSyncComparison::actionLayout(renderer, screen, metrics, true);
    const char* actionLabels[] = {tr(STR_UPDATE), tr(STR_NOT_NOW)};
    TouchActionButtons::draw(renderer, actions, actionLabels, 0, -1, UI_10_FONT_ID);
  }
}

void drawFailure(const GfxRenderer& renderer, const Rect& screen, const ThemeMetrics& metrics, const int top,
                 const char* message) {
  UITheme::drawCenteredText(renderer, screen, UI_10_FONT_ID, top, tr(STR_SYNC_FAILED_MSG), true, EpdFontFamily::BOLD);
  const int messageWidth = screen.width - metrics.contentSidePadding * 2;
  const int lineHeight = renderer.getLineHeight(UI_10_FONT_ID);
  const auto messageLines = renderer.wrappedText(UI_10_FONT_ID, message, messageWidth, 3);
  int messageY = top + 40;
  for (const auto& line : messageLines) {
    UITheme::drawCenteredText(renderer, screen, UI_10_FONT_ID, messageY, line.c_str());
    messageY += lineHeight + 4;
  }
}

}  // namespace BookOrbitSyncScreens
