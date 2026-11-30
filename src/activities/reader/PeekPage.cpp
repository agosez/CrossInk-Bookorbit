#include "PeekPage.h"

#include <HalStorage.h>
#include <Logging.h>
#include <OwnedFileSwap.h>

#include <cmath>
#include <cstring>

namespace PeekPage {
namespace {
constexpr uint32_t MAGIC = 0x4B454550;  // "PEEK"
// magic, spine, paragraph, progress: the device's byte order, as BookSaveTime.
constexpr size_t SIZE = sizeof(uint32_t) + sizeof(uint16_t) + sizeof(uint16_t) + sizeof(float);
}  // namespace

Pin load(const std::string& stateDir, const int spineCount) {
  Pin pin;
  if (stateDir.empty()) return pin;
  const std::string path = stateDir + FILE_NAME;
  if (!OwnedFileSwap::recover(path) || !Storage.exists(path.c_str())) return pin;
  FsFile file;
  if (!Storage.openFileForRead("PEEK", path, file)) return pin;
  uint8_t raw[SIZE] = {};
  const int length = file.read(raw, sizeof(raw));
  file.close();
  uint32_t magic = 0;
  uint16_t spine = 0;
  uint16_t paragraph = UINT16_MAX;
  float progress = 0.0f;
  if (length == static_cast<int>(sizeof(raw))) {
    memcpy(&magic, raw, sizeof(magic));
    memcpy(&spine, raw + 4, sizeof(spine));
    memcpy(&paragraph, raw + 6, sizeof(paragraph));
    memcpy(&progress, raw + 8, sizeof(progress));
  }
  if (magic != MAGIC || spine >= spineCount || !std::isfinite(progress) || progress < 0.0f || progress > 1.0f) {
    LOG_ERR("PEEK", "Ignoring damaged peek page pin %s", path.c_str());
    return pin;
  }
  pin.valid = true;
  pin.spineIndex = spine;
  pin.progress = progress;
  pin.paragraphIndex = paragraph;
  return pin;
}

bool save(const std::string& stateDir, const Pin& pin) {
  if (stateDir.empty()) return false;
  const std::string path = stateDir + FILE_NAME;
  if (!pin.valid) {
    if (!OwnedFileSwap::recover(path)) return false;
    return !Storage.exists(path.c_str()) || Storage.remove(path.c_str());
  }
  uint8_t raw[SIZE];
  memcpy(raw, &MAGIC, sizeof(MAGIC));
  memcpy(raw + 4, &pin.spineIndex, sizeof(pin.spineIndex));
  memcpy(raw + 6, &pin.paragraphIndex, sizeof(pin.paragraphIndex));
  memcpy(raw + 8, &pin.progress, sizeof(pin.progress));
  return OwnedFileSwap::save("PEEK", path, raw, sizeof(raw));
}

}  // namespace PeekPage
