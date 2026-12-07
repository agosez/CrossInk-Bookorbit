#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "RecentBooksStore.h"

/**
 * Marks as finished the Recent Books that BookOrbit lists as read: read to the end on
 * another device, or marked read on the server. Each is finished as if it had been here
 * (BookActions::markBookFinishedElsewhere()), so Remove from Recents and Move to /Read
 * apply to it too; the device that read it is the one that dates and counts it.
 *
 * Only the catalog's downloads not finished here are asked about: the download index gives
 * their server ids, and one listing request their read statuses. BookOrbit keeps a book
 * read until it sees it read again (a position well behind the last one, or a reading
 * session), when it lists it as "rereading": a book being read here does not stay read
 * on the server.
 *
 * A server finish is applied once. A marker in the book's cache folder, which a move to
 * /Read takes along, records it until the server lists the book as anything but read, so a
 * book marked unfinished here is not finished again by the next sync.
 *
 * Runs in two halves around the network, from BookOrbitHomeSync: the request with Wi-Fi up,
 * the marking (which may open the EPUB and move it) once Wi-Fi is down and the TLS session
 * has left the loop task's stack.
 */
class BookOrbitFinishedSync {
 public:
  // Wi-Fi up: asks the server about the Recent Books not finished here.
  void fetch();
  // Wi-Fi down: finishes the ones the server lists as read. cancelled is polled between books.
  void apply(bool (*cancelled)());

 private:
  enum class ServerState : uint8_t { Unlisted, Read, NotRead };
  static constexpr size_t MAX_BOOKS = static_cast<size_t>(RecentBooksStore::MAX_RECENT_BOOKS);

  // The catalog books asked about, in Recent Books order.
  std::vector<std::string> paths;
  std::vector<std::string> titles;
  std::array<ServerState, MAX_BOOKS> states{};
};
