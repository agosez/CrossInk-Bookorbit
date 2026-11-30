#pragma once

#include <HalStorage.h>
#include <Logging.h>

#include <cstdint>
#include <cstring>
#include <ctime>
#include <string>

#include "util/InPlaceFileWrite.h"

// When this device last moved a book's reading position, in UTC epoch seconds: the local
// half of "the newest save wins" (BookOrbitSmartSync::decideNewestSave). The progress
// record carries no time of its own and keeps its format, so the time sits beside it in
// the book's state dir (BookContentId::bookStateDir) as saved_at.bin: a magic and the
// epoch, in the device's byte order. A save made while the clock is not plausible removes
// the file, so a stale time never outranks a newer save; no file reads as "not known".
namespace BookSaveTime {

constexpr char FILE_NAME[] = "/saved_at.bin";
constexpr uint32_t MAGIC = 0x42535654;  // "BSVT"
constexpr size_t SIZE = sizeof(uint32_t) + sizeof(int64_t);
// 2020-01-01, as WallClock::MIN_PLAUSIBLE_EPOCH.
constexpr int64_t MIN_PLAUSIBLE_EPOCH = 1577836800;

// The save time of the book whose state dir this is, 0 when not known.
inline int64_t read(const std::string& stateDir) {
  if (stateDir.empty()) return 0;
  const std::string path = stateDir + FILE_NAME;
  if (!Storage.exists(path.c_str())) return 0;
  FsFile file;
  if (!Storage.openFileForRead("BST", path, file)) return 0;
  uint8_t raw[SIZE] = {};
  const int length = file.read(raw, sizeof(raw));
  file.close();
  if (length != static_cast<int>(sizeof(raw))) return 0;
  uint32_t magic = 0;
  int64_t epoch = 0;
  memcpy(&magic, raw, sizeof(magic));
  memcpy(&epoch, raw + sizeof(magic), sizeof(epoch));
  return magic == MAGIC && epoch >= MIN_PLAUSIBLE_EPOCH ? epoch : 0;
}

// Records epoch as the book's save time; an implausible one forgets it.
inline void record(const std::string& stateDir, const int64_t epoch) {
  if (stateDir.empty()) return;
  const std::string path = stateDir + FILE_NAME;
  if (epoch < MIN_PLAUSIBLE_EPOCH) {
    if (Storage.exists(path.c_str())) Storage.remove(path.c_str());
    return;
  }
  uint8_t raw[SIZE];
  memcpy(raw, &MAGIC, sizeof(MAGIC));
  memcpy(raw + sizeof(MAGIC), &epoch, sizeof(epoch));
  // In place: a fixed-size file rewritten on every page-turn save.
  if (!writeFileInPlace("BST", path.c_str(), raw, sizeof(raw))) Storage.remove(path.c_str());
}

// This device just moved the position.
inline void recordNow(const std::string& stateDir) { record(stateDir, static_cast<int64_t>(time(nullptr))); }

}  // namespace BookSaveTime
