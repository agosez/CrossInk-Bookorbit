#pragma once

#include <cstdint>
#include <string>

/**
 * Whether the BookOrbit server answers, and whether the user still wants it to.
 *
 * The HTTP client's connect blocks for its whole timeout: neither the DNS lookup nor the TCP
 * connect under it can be interrupted, so a server that is off froze the screen for minutes
 * with Back ignored. reachable() makes that first connection on its own instead, without
 * blocking, within CONNECT_LIMIT_MS and polling the operation's stop check; the request only
 * follows once the server has accepted one.
 *
 * Loop task only.
 */
namespace BookOrbitServer {

// The DNS lookup and the TCP connect together.
constexpr uint32_t CONNECT_LIMIT_MS = 10000;

/**
 * One sync, page load or download, for as long as it lives: what stops it, and what it has
 * learnt of the server. Once stopped it stays stopped, and every request it still makes fails
 * at once. An operation started inside another replaces it until it ends.
 */
class Operation {
 public:
  using StopCheck = bool (*)(void* context);
  Operation(StopCheck check, void* context);
  ~Operation();
  Operation(const Operation&) = delete;
  Operation& operator=(const Operation&) = delete;

  bool stopped() const { return stopped_; }

 private:
  friend bool stopRequested();
  friend bool reachable(const std::string& url);
  friend void lost();

  StopCheck check;
  void* context;
  Operation* outer;
  bool stopped_ = false;
  bool reached = false;
  bool unreachable = false;
  uint32_t unreachableAt = 0;
};

// Polls the current operation's stop check. False without an operation.
bool stopRequested();

// False when the server does not accept a connection, or when the operation is stopped. Asked
// before each request: it only connects until the server has answered once, and for a while
// after a failure it says no at once, so that a sync's remaining steps do not each wait.
bool reachable(const std::string& url);

// A request got no answer: the next one checks again.
void lost();

struct Address {
  std::string host;
  uint16_t port = 0;
};
// The host and port an http(s) URL connects to. False when it has none.
bool parseAddress(const std::string& url, Address& out);

}  // namespace BookOrbitServer
