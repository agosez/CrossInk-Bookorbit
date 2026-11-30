#include "ReaderRecapActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>

#include <algorithm>
#include <cstdio>

#include "MappedInputManager.h"
#include "components/UITheme.h"
#include "fontIds.h"

void ReaderRecapActivity::onEnter() {
  Activity::onEnter();
  LOG_INF("RECAP", "Recap card: away=%s days=%u", awayKnown ? "known" : "unknown", static_cast<unsigned>(awayDays));
  requestUpdate();
}

void ReaderRecapActivity::loop() {
  int x = 0;
  int y = 0;
  // Any button, or a tap, goes on reading: the card only reminds.
  if (mappedInput.wasAnyReleased() || mappedInput.wasScreenTapped(x, y)) {
    LOG_INF("RECAP", "Recap card dismissed");
    finish();
  }
}

void ReaderRecapActivity::render(RenderLock&&) {
  renderer.clearScreen();
  const auto& metrics = UITheme::getInstance().getMetrics();
  const auto safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  const int padding = std::max(16, metrics.contentSidePadding);
  const int cardX = safe.x + padding;
  const int cardW = std::max(1, safe.width - padding * 2);
  const int textX = cardX + padding;
  const int textW = std::max(1, cardW - padding * 2);
  const int titleHeight = renderer.getLineHeight(UI_12_FONT_ID);
  const int bodyHeight = renderer.getLineHeight(UI_10_FONT_ID);
  const int gap = std::max(8, metrics.verticalSpacing);

  const auto chapterLines =
      chapterTitle.empty() ? std::vector<std::string>{}
                           : renderer.wrappedText(UI_12_FONT_ID, chapterTitle.c_str(), textW, 2, EpdFontFamily::BOLD);
  char away[48] = {};
  if (awayKnown) {
    if (awayDays == 1) {
      snprintf(away, sizeof(away), "%s", tr(STR_RECAP_AWAY_ONE_DAY));
    } else {
      snprintf(away, sizeof(away), tr(STR_RECAP_AWAY_DAYS_FORMAT), static_cast<unsigned>(awayDays));
    }
  }
  // Whatever room is left goes to the last lines read.
  const int fixedHeight = padding * 2 + titleHeight + gap + static_cast<int>(chapterLines.size()) * titleHeight +
                          (away[0] ? gap + bodyHeight : 0) + gap * 2;
  const int maxCardH = safe.height - padding * 2;
  const int quoteLineBudget = std::clamp((maxCardH - fixedHeight) / std::max(1, bodyHeight), 0, 10);
  std::vector<std::string> quoteLines;
  if (!lastLines.empty() && quoteLineBudget > 0) {
    std::string quoted;
    quoted.reserve(lastLines.size() + 4);
    quoted = "\xE2\x80\xA6";  // the lines pick up mid-paragraph
    quoted += lastLines;
    quoteLines = renderer.wrappedText(UI_10_FONT_ID, quoted.c_str(), textW, quoteLineBudget, EpdFontFamily::ITALIC);
  }

  const int cardH = fixedHeight + static_cast<int>(quoteLines.size()) * bodyHeight - (quoteLines.empty() ? gap * 2 : 0);
  const int cardY = safe.y + std::max(0, (safe.height - cardH) / 2);
  renderer.drawRoundedRect(cardX, cardY, cardW, cardH, 2, 12, true);

  int y = cardY + padding;
  renderer.drawText(UI_12_FONT_ID, textX, y, tr(STR_RECAP_TITLE), true, EpdFontFamily::BOLD);
  y += titleHeight + gap;
  for (const auto& line : chapterLines) {
    renderer.drawText(UI_12_FONT_ID, textX, y, line.c_str(), true, EpdFontFamily::BOLD);
    y += titleHeight;
  }
  if (away[0]) {
    y += gap;
    renderer.drawText(UI_10_FONT_ID, textX, y, away);
    y += bodyHeight;
  }
  if (!quoteLines.empty()) {
    y += gap;
    renderer.drawLine(textX, y, textX + textW, y);
    y += gap;
    for (const auto& line : quoteLines) {
      renderer.drawText(UI_10_FONT_ID, textX, y, line.c_str(), true, EpdFontFamily::ITALIC);
      y += bodyHeight;
    }
  }

  const auto labels = mappedInput.mapLabels("", tr(STR_CONTINUE), "", "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4, true);
  renderer.displayBuffer();
}
