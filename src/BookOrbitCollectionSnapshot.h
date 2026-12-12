#pragma once

#include <HalStorage.h>

#include <string>

namespace BookOrbitCollections {

// The path also covers an evicted download-index entry. Mark digests protect
// local reading changes that still need this EPUB for upload.
struct Member {
  int64_t book = 0;
  int64_t file = 0;
  std::string path, variant, version, localHash, remoteHash, highlights, bookmarks;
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
  bool append(const Member& member);
  bool publish();
  uint32_t count = 0;

 private:
  const std::string path;
  HalFile input, output, strings;
  uint32_t written = 0;
  bool staging = false;
};
}  // namespace BookOrbitCollections
