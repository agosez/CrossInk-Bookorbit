#pragma once

enum class BookOrbitMatch { Unknown, Matched, Unmatched, Outdated };

// Either exchange can identify the document. An explicit rejection takes
// precedence over a match, and an outdated copy has its own update flow.
struct BookOrbitExchangeResult {
  BookOrbitMatch match;
  bool complete;

  static BookOrbitExchangeResult rejected(bool outdated) {
    return {outdated ? BookOrbitMatch::Outdated : BookOrbitMatch::Unmatched, false};
  }

  void include(const BookOrbitExchangeResult& other) {
    if (match == BookOrbitMatch::Unknown || other.match == BookOrbitMatch::Outdated ||
        (other.match == BookOrbitMatch::Unmatched && match != BookOrbitMatch::Outdated)) {
      match = other.match;
    }
    complete = complete && other.complete;
  }
};
