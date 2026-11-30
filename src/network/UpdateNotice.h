#pragma once

#include <cstddef>
#include <cstring>
#include <string>

#include "FirmwareVersion.h"

// The quiet update check (spec Phase N3). Every sleep sync with Wi-Fi asks GitHub for Joy's
// latest release and leaves the answer on the card; the next time Home shows, a small popup
// offers a newer build once (UpdateNoticeActivity). The file is two lines, "tag\n0|1\n": the
// latest release that is newer than the firmware that checked, and whether its popup has
// already been shown (or answered with Later). No file means no newer release.
namespace UpdateNotice {

constexpr char PATH[] = "/.crosspoint/update_notice.txt";
// GitHub tags are short ("v2.0.0+bookorbit.1.build.12"); anything longer is not ours.
constexpr size_t MAX_TAG_LENGTH = 96;

struct Notice {
  std::string tag;
  bool dismissed = false;
};

// Reads the file's text. False when it is not two well-formed lines.
inline bool parse(const char* text, const size_t length, Notice& out) {
  if (text == nullptr) return false;
  const char* end = text + length;
  const char* newline = static_cast<const char*>(memchr(text, '\n', length));
  if (newline == nullptr) return false;
  // A file edited on a computer may end its lines in "\r\n".
  const char* tagEnd = newline > text && newline[-1] == '\r' ? newline - 1 : newline;
  const size_t tagLength = static_cast<size_t>(tagEnd - text);
  if (tagLength == 0 || tagLength > MAX_TAG_LENGTH) return false;
  const char* flag = newline + 1;
  if (flag >= end || (*flag != '0' && *flag != '1')) return false;
  if (flag + 1 < end && flag[1] != '\n' && flag[1] != '\r') return false;
  for (const char* c = text; c < tagEnd; ++c) {
    if (*c == '\r' || *c == '\0') return false;
  }
  out.tag.assign(text, tagLength);
  out.dismissed = *flag == '1';
  return true;
}

// The file's text for `notice`; empty when the tag cannot be stored.
inline std::string serialize(const Notice& notice) {
  if (notice.tag.empty() || notice.tag.size() > MAX_TAG_LENGTH || notice.tag.find('\n') != std::string::npos) {
    return {};
  }
  std::string text;
  text.reserve(notice.tag.size() + 3);
  text += notice.tag;
  text += '\n';
  text += notice.dismissed ? '1' : '0';
  text += '\n';
  return text;
}

// What a check that found `latestTag` leaves on the card, given what it found there before
// (`stored`, or nullptr) and the firmware that is running. False means no notice at all: the
// release is not newer, or is not ours to compare. A popup already shown stays hidden until a
// release newer than the one it showed appears.
inline bool afterCheck(const Notice* stored, const char* latestTag, const char* runningVersion, Notice& out) {
  if (latestTag == nullptr || *latestTag == '\0' || strlen(latestTag) > MAX_TAG_LENGTH) return false;
  if (firmware_version::compare(latestTag, runningVersion) <= 0) return false;
  out.tag = latestTag;
  out.dismissed = stored != nullptr && stored->dismissed &&
                  (stored->tag == latestTag || (firmware_version::isComparable(stored->tag.c_str()) &&
                                                firmware_version::compare(latestTag, stored->tag.c_str()) <= 0));
  return true;
}

// Whether Home should offer `notice` to the firmware that is running now. A build installed
// since the check (by the popup, Settings, or the SD card) makes it stale.
inline bool shouldShow(const Notice& notice, const char* runningVersion) {
  return !notice.dismissed && firmware_version::compare(notice.tag.c_str(), runningVersion) > 0;
}

// The build number the popup names, or the tag itself for a release without one.
inline std::string buildLabel(const Notice& notice) {
  const int build = firmware_version::parseBuildNumber(notice.tag.c_str());
  return build > 0 ? std::to_string(build) : notice.tag;
}

// Built only under CROSSINK_APP_SLEEP_UPDATE_CHECK (UpdateNotice.cpp).
// The sleep sync's step, on its Wi-Fi: asks GitHub for the latest release and stores the
// answer. A failed check leaves the card as it was.
void checkQuietly();
// The notice on the card, if any.
bool load(Notice& out);
// Records that the popup for `notice` has been shown, so it never shows twice.
bool markShown(const Notice& notice);

}  // namespace UpdateNotice
