#include "BookOrbitCollectionSnapshot.h"

#include <FilePublication.h>
#include <FsHelpers.h>
#include <OwnedFileSwap.h>
#include <Serialization.h>

#include <algorithm>
#include <cstring>

namespace BookOrbitCollections {
namespace {
constexpr char MAGIC[] = "BOC1";
constexpr size_t HEADER_BYTES = 8;   // magic and uint32 count
constexpr size_t RECORD_BYTES = 31;  // two int64 IDs, uint32 string offset, uint8 downloaded, five uint16 lengths
constexpr size_t LIMITS[] = {319, 19, 39, 32, 32};
constexpr std::string Member::* FIELDS[] = {&Member::path, &Member::variant, &Member::version, &Member::localHash,
                                            &Member::remoteHash};
constexpr size_t FIELD_COUNT = sizeof(FIELDS) / sizeof(FIELDS[0]);
}  // namespace

Snapshot::~Snapshot() {
  input.close();
  output.close();
  strings.close();
  if (staging) {
    Storage.remove((path + ".tmp").c_str());
    Storage.remove((path + ".strings.tmp").c_str());
  }
}

bool Snapshot::open() {
  if (!OwnedFileSwap::recover(path)) return false;
  if (!Storage.exists(path.c_str())) return true;
  char magic[4];
  if (!Storage.openFileForRead("Collections", path, input) || input.read(magic, 4) != 4 ||
      memcmp(magic, MAGIC, 4) != 0 || !serialization::tryReadPod(input, count))
    return false;
  const auto size = input.fileSize64();
  return count ? HEADER_BYTES + uint64_t(count) * RECORD_BYTES < size : size == HEADER_BYTES;
}

bool Snapshot::stage() {
  staging = true;
  return Storage.openFileForWrite("Collections", path + ".tmp", output) && output.write(MAGIC, 4) == 4 &&
         serialization::tryWritePod(output, written) &&
         Storage.openFileForWrite("Collections", path + ".strings.tmp", strings);
}

bool Snapshot::read(uint32_t index, Member& member) {
  uint16_t lengths[FIELD_COUNT];
  uint32_t offset;
  uint8_t downloaded;
  if (index >= count || !input.seek64(HEADER_BYTES + uint64_t(index) * RECORD_BYTES) ||
      !serialization::tryReadPod(input, member.book) || !serialization::tryReadPod(input, member.file) ||
      !serialization::tryReadPod(input, offset) || !serialization::tryReadPod(input, downloaded) ||
      !serialization::tryReadPod(input, lengths) || member.book <= 0 || member.file <= 0)
    return false;
  member.downloaded = downloaded != 0;
  const uint64_t start = HEADER_BYTES + uint64_t(count) * RECORD_BYTES + offset;
  if (!input.seek64(start)) return false;
  for (size_t i = 0; i < FIELD_COUNT; ++i) {
    auto& value = member.*FIELDS[i];
    if (lengths[i] > LIMITS[i]) return false;
    value.resize(lengths[i]);
    if (lengths[i] && (input.read(&value[0], lengths[i]) != lengths[i] || value.find('\0') != std::string::npos))
      return false;
  }
  return FilePublication::isSafeDestination(member.path.c_str()) && FsHelpers::hasEpubExtension(member.path) &&
         (index + 1 != count || input.position() == input.fileSize64());
}

bool Snapshot::append(const Member& member) {
  uint16_t lengths[FIELD_COUNT];
  const uint32_t offset = strings.position();
  const uint8_t downloaded = member.downloaded ? 1 : 0;
  // Until the whole record is down.
  const bool usable = intact;
  intact = false;
  for (size_t i = 0; i < FIELD_COUNT; ++i) {
    const auto& value = member.*FIELDS[i];
    if (value.size() > LIMITS[i]) return false;
    lengths[i] = value.size();
    if (!value.empty() && strings.write(value.data(), value.size()) != value.size()) return false;
  }
  if (!serialization::tryWritePod(output, member.book) || !serialization::tryWritePod(output, member.file) ||
      !serialization::tryWritePod(output, offset) || !serialization::tryWritePod(output, downloaded) ||
      !serialization::tryWritePod(output, lengths))
    return false;
  ++written;
  intact = usable;
  return intact;
}

bool Snapshot::publish() {
  if (!intact || !strings.sync() || !strings.seekSet(0)) return false;
  uint8_t buffer[256];
  size_t left = strings.size();
  while (left) {
    const size_t size = std::min(left, sizeof(buffer));
    if (strings.read(buffer, size) != static_cast<int>(size) || output.write(buffer, size) != size) return false;
    left -= size;
  }
  if (!strings.close() || !Storage.remove((path + ".strings.tmp").c_str()) || !output.seekSet(4) ||
      !serialization::tryWritePod(output, written) || !output.sync() || !output.close())
    return false;
  input.close();
  if (!OwnedFileSwap::publish(path, path + ".tmp")) return false;
  staging = false;
  return true;
}
}  // namespace BookOrbitCollections
