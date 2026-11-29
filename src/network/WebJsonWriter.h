#pragma once

#include <WebServer.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

// Streams JSON responses in bounded pieces. This avoids holding
// both an ArduinoJson document and its serialized String in the fragmented
// network heap, and gives WiFi a chance to drain each piece before the next.
class WebJsonWriter {
 public:
  explicit WebJsonWriter(WebServer& server) : server_(server) {}

  void append(const char* text) { append(text, strlen(text)); }

  void append(const char* text, size_t textLength) {
    while (textLength > 0) {
      if (length_ == sizeof(buffer_)) flush();
      const size_t copyLength = std::min(textLength, sizeof(buffer_) - length_);
      memcpy(buffer_ + length_, text, copyLength);
      length_ += copyLength;
      text += copyLength;
      textLength -= copyLength;
    }
  }

  // ArduinoJson writer interface: serialize without a full-size output copy.
  size_t write(const uint8_t value) {
    append(reinterpret_cast<const char*>(&value), 1);
    return 1;
  }

  size_t write(const uint8_t* data, const size_t length) {
    append(reinterpret_cast<const char*>(data), length);
    return length;
  }

  void appendUnsigned(unsigned long value) {
    char number[16];
    const int length = snprintf(number, sizeof(number), "%lu", value);
    append(number, static_cast<size_t>(length));
  }

  void appendJsonString(const char* value) {
    append("\"");
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(value); *p; ++p) {
      switch (*p) {
        case '\"':
          append("\\\"");
          break;
        case '\\':
          append("\\\\");
          break;
        case '\b':
          append("\\b");
          break;
        case '\f':
          append("\\f");
          break;
        case '\n':
          append("\\n");
          break;
        case '\r':
          append("\\r");
          break;
        case '\t':
          append("\\t");
          break;
        default:
          if (*p < 0x20) {
            static constexpr char kHexDigits[] = "0123456789ABCDEF";
            const char escaped[] = {'\\', 'u', '0', '0', kHexDigits[*p >> 4], kHexDigits[*p & 0x0F]};
            append(escaped, sizeof(escaped));
          } else {
            append(reinterpret_cast<const char*>(p), 1);
          }
          break;
      }
    }
    append("\"");
  }

  void flush() {
    if (length_ == 0) return;
    server_.sendContent(buffer_, length_);
    length_ = 0;
  }

 private:
  static constexpr size_t BUFFER_SIZE = 192;
  WebServer& server_;
  char buffer_[BUFFER_SIZE];
  size_t length_ = 0;
};
