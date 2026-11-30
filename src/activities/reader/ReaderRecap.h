#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

class Page;

// "Previously…" recap card (this fork): reopening a book after Settings > Reader > Recap
// After Time Away days or more shows the chapter, how long the book was put down and the
// last lines of the page before the resume page.
//
// The time away is measured from the book's save time (BookSaveTime, saved_at.bin), the
// moment this device, or a sync it took, last moved the position. Books last read before
// this firmware have no save time and get no card. The clock comes from trustedtime: when
// it is unknown the time away cannot be measured, so the card shows without its "away"
// line, once for that save. A save made while the clock is unknown removes the save time,
// so that case cannot repeat page after page.
namespace ReaderRecap {

constexpr uint32_t SECONDS_PER_DAY = 24UL * 60UL * 60UL;

struct Decision {
  bool show = false;
  // False when the clock is unknown: the card leaves out its "away" line.
  bool awayKnown = false;
  uint32_t awayDays = 0;
};

// savedAt: the book's save time (0 = none). now: trustworthy epoch seconds, 0 = unknown.
// thresholdDays: the setting, 0 = off.
constexpr Decision decide(const int64_t savedAt, const int64_t now, const uint8_t thresholdDays) {
  Decision decision;
  if (thresholdDays == 0 || savedAt <= 0) return decision;
  if (now <= 0) {
    decision.show = true;
    return decision;
  }
  if (now < savedAt) return decision;
  const int64_t days = (now - savedAt) / static_cast<int64_t>(SECONDS_PER_DAY);
  if (days < thresholdDays) return decision;
  decision.show = true;
  decision.awayKnown = true;
  decision.awayDays = days > UINT16_MAX ? UINT16_MAX : static_cast<uint32_t>(days);
  return decision;
}

// The card is shown once per save time: a reopen, a silent restart or a wake before the
// next page turn must not bring it back. recap_seen.bin in the book's state dir keeps
// the save time it was shown for.
bool alreadyShown(const std::string& stateDir, int64_t savedAt);
void markShown(const std::string& stateDir, int64_t savedAt);

// The text of the page's last `lines` text lines, words joined with single spaces (a
// word broken by an inserted hyphen is joined back). Returns the length written.
size_t lastLines(const Page& page, int lines, char* out, size_t outSize);

}  // namespace ReaderRecap
