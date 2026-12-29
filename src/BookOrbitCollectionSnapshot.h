#pragma once

#include <HalStorage.h>

#include <string>

namespace BookOrbitCollections {

// A book of the chosen collections and its copy on the card. The path also covers a book the
// download index no longer lists.
struct Member {
  int64_t book = 0;
  int64_t file = 0;
  // The collection sync put this copy on the card, so it may take it away again. A copy that was
  // there first (USB, another app, the catalog) is the user's: updated, never deleted.
  bool downloaded = false;
  std::string path, variant, version, localHash, remoteHash;
};

// Like the download index: versioned magic, count, fixed-width records, then
// packed strings. read() uses a record number, even when paths change length.
class Snapshot {
 public:
  explicit Snapshot(const std::string& dir) : path(dir + "/members.bin") {}
  ~Snapshot();
  bool open();
  bool stage();
  bool read(uint32_t index, Member& member);
  // A failed append leaves the new file unusable: publish() then refuses it, and the previous
  // snapshot stays.
  bool append(const Member& member);
  bool publish();
  uint32_t count = 0;

 private:
  const std::string path;
  HalFile input, output, strings;
  uint32_t written = 0;
  bool staging = false;
  bool intact = true;
};
}  // namespace BookOrbitCollections
