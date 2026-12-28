#pragma once
#include <cstdint>
#include <string>
class Epub {
 public:
  static uint64_t legacyCachePathHash(const std::string&) { return 42; }
  int getSpineItemsCount() const { return 10; }
  // The book's own path, which this fork hashes for the content-keyed progress copy.
  const std::string& getPath() const {
    static const std::string path = "/book.epub";
    return path;
  }
  const std::string& getCachePath() const {
    static const std::string path = "/epub";
    return path;
  }
};
