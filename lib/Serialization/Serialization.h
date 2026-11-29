#pragma once
#include <HalStorage.h>

#include <iostream>
#include <limits>
#include <string>

namespace serialization {
// Upper bound for any length-prefixed string read back from the SD card. Every
// string the firmware serializes (paths, titles, SSIDs, passwords, anchors) is
// far below this. A damaged file can hold any 32-bit length; resizing to it would
// call operator new, which aborts on failure with exceptions disabled, so a
// corrupt state file could crash the device on every boot.
constexpr uint32_t MAX_SERIALIZED_STRING_LENGTH = 8192;

template <typename T>
inline void writePod(std::ostream& os, const T& value) {
  os.write(reinterpret_cast<const char*>(&value), sizeof(T));
}

template <typename T>
inline void writePod(FsFile& file, const T& value) {
  file.write(reinterpret_cast<const uint8_t*>(&value), sizeof(T));
}

template <typename T>
inline bool tryWritePod(FsFile& file, const T& value) {
  return file.write(reinterpret_cast<const uint8_t*>(&value), sizeof(T)) == sizeof(T);
}

template <typename T>
inline void readPod(std::istream& is, T& value) {
  is.read(reinterpret_cast<char*>(&value), sizeof(T));
}

template <typename T>
inline void readPod(FsFile& file, T& value) {
  file.read(reinterpret_cast<uint8_t*>(&value), sizeof(T));
}

template <typename T>
inline bool tryReadPod(FsFile& file, T& value) {
  return file.read(reinterpret_cast<uint8_t*>(&value), sizeof(T)) == sizeof(T);
}

inline void writeString(std::ostream& os, const std::string& s) {
  const uint32_t len = s.size();
  writePod(os, len);
  os.write(s.data(), len);
}

inline void writeString(FsFile& file, const std::string& s) {
  const uint32_t len = s.size();
  writePod(file, len);
  file.write(reinterpret_cast<const uint8_t*>(s.data()), len);
}

inline bool tryWriteString(FsFile& file, const std::string& s) {
  const uint32_t len = s.size();
  return tryWritePod(file, len) && (len == 0 || file.write(reinterpret_cast<const uint8_t*>(s.data()), len) == len);
}

// Returns false (leaving `s` empty) on a short read or an implausible length.
inline bool readString(std::istream& is, std::string& s) {
  uint32_t len = 0;
  readPod(is, len);
  if (!is || len > MAX_SERIALIZED_STRING_LENGTH) {
    s.clear();
    is.setstate(std::ios::failbit);
    return false;
  }
  s.resize(len);
  if (len > 0) {
    is.read(&s[0], len);
  }
  if (!is) {
    s.clear();
    return false;
  }
  return true;
}

// Returns false (leaving `s` empty) on a short read or an implausible length.
inline bool readString(FsFile& file, std::string& s) {
  uint32_t len = 0;
  if (!tryReadPod(file, len) || len > MAX_SERIALIZED_STRING_LENGTH) {
    s.clear();
    return false;
  }
  s.resize(len);
  if (len > 0 && file.read(&s[0], len) != static_cast<int>(len)) {
    s.clear();
    return false;
  }
  return true;
}

inline bool tryReadString(FsFile& file, std::string& s) {
  uint32_t len = 0;
  if (!tryReadPod(file, len)) {
    return false;
  }
  if (len > MAX_SERIALIZED_STRING_LENGTH || static_cast<size_t>(len) > s.max_size()) {
    return false;
  }
  s.resize(len);
  const int readLen = static_cast<int>(len);
  return len == 0 || file.read(&s[0], readLen) == readLen;
}
}  // namespace serialization
