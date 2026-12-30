#include "BookOrbitServer.h"

#include <Arduino.h>
#include <Logging.h>
#include <fcntl.h>
#include <sys/select.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <cstring>

#ifdef SIMULATOR
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#else
#include <esp_netif.h>
#include <lwip/dns.h>
#include <lwip/inet.h>
#include <lwip/sockets.h>
#endif

namespace BookOrbitServer {
namespace {
constexpr uint32_t POLL_MS = 50;
// How long a server that did not answer is taken to be down, within one operation.
constexpr uint32_t RETRY_AFTER_MS = 15000;

Operation* current = nullptr;
// Outside an operation (nothing to stop it, nothing remembered but this).
bool reachedOutside = false;

struct Endpoint {
  sockaddr_storage address = {};
  socklen_t length = 0;
};

bool timeLeft(const uint32_t started) { return millis() - started < CONNECT_LIMIT_MS; }

#ifdef SIMULATOR
bool resolve(const Address& server, uint32_t, Endpoint& out) {
  addrinfo hints = {};
  hints.ai_socktype = SOCK_STREAM;
  addrinfo* found = nullptr;
  if (getaddrinfo(server.host.c_str(), std::to_string(server.port).c_str(), &hints, &found) != 0 || !found) {
    return false;
  }
  memcpy(&out.address, found->ai_addr, found->ai_addrlen);
  out.length = found->ai_addrlen;
  freeaddrinfo(found);
  return true;
}
#else
enum class Lookup : uint8_t { Pending, Found, Failed };
// Static: lwIP answers a lookup in its own task, possibly after this one gave up on it. The
// number tells that late answer from the current lookup's.
std::atomic<uint32_t> lookupNumber{0};
std::atomic<Lookup> lookup{Lookup::Failed};
ip_addr_t lookupAddress;

void onLookup(const char*, const ip_addr_t* address, void* number) {
  if (reinterpret_cast<uintptr_t>(number) != lookupNumber.load()) return;
  if (address) lookupAddress = *address;
  lookup.store(address ? Lookup::Found : Lookup::Failed);
}

// In lwIP's context, as its DNS client requires.
esp_err_t startLookup(void* host) {
  void* const number = reinterpret_cast<void*>(static_cast<uintptr_t>(lookupNumber.fetch_add(1) + 1));
  lookup.store(Lookup::Pending);
  ip_addr_t address;
  const err_t err = dns_gethostbyname(static_cast<const char*>(host), &address, onLookup, number);
  if (err != ERR_INPROGRESS) onLookup(nullptr, err == ERR_OK ? &address : nullptr, number);
  return ESP_OK;
}

bool resolve(const Address& server, const uint32_t started, Endpoint& out) {
  if (esp_netif_tcpip_exec(startLookup, const_cast<char*>(server.host.c_str())) != ESP_OK) return false;
  while (lookup.load() == Lookup::Pending) {
    if (!timeLeft(started) || stopRequested()) return false;
    delay(POLL_MS);
  }
  if (lookup.load() != Lookup::Found) return false;
#if LWIP_IPV6
  if (IP_IS_V6(&lookupAddress)) {
    auto* v6 = reinterpret_cast<sockaddr_in6*>(&out.address);
    v6->sin6_family = AF_INET6;
    v6->sin6_port = htons(server.port);
    inet6_addr_from_ip6addr(&v6->sin6_addr, ip_2_ip6(&lookupAddress));
    out.length = sizeof(sockaddr_in6);
    return true;
  }
#endif
  auto* v4 = reinterpret_cast<sockaddr_in*>(&out.address);
  v4->sin_family = AF_INET;
  v4->sin_port = htons(server.port);
  inet_addr_from_ip4addr(&v4->sin_addr, ip_2_ip4(&lookupAddress));
  out.length = sizeof(sockaddr_in);
  return true;
}
#endif

bool connects(const Endpoint& endpoint, const uint32_t started) {
  const int fd = socket(endpoint.address.ss_family, SOCK_STREAM, 0);
  if (fd < 0) {
    LOG_ERR("BookOrbit", "No socket to reach the server with (errno=%d)", errno);
    return false;
  }
  fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
  bool connected = connect(fd, reinterpret_cast<const sockaddr*>(&endpoint.address), endpoint.length) == 0;
  if (!connected && errno == EINPROGRESS) {
    while (timeLeft(started) && !stopRequested()) {
      fd_set writable;
      FD_ZERO(&writable);
      FD_SET(fd, &writable);
      timeval wait = {};
      wait.tv_usec = POLL_MS * 1000;
      const int ready = select(fd + 1, nullptr, &writable, nullptr, &wait);
      if (ready == 0) continue;
      int error = 0;
      socklen_t size = sizeof(error);
      connected = ready > 0 && getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &size) == 0 && error == 0;
      break;
    }
  }
  close(fd);
  return connected;
}
}  // namespace

Operation::Operation(const StopCheck check, void* context) : check(check), context(context), outer(current) {
  current = this;
}

Operation::~Operation() { current = outer; }

bool stopRequested() {
  if (!current) return false;
  if (!current->stopped_) current->stopped_ = current->check(current->context);
  return current->stopped_;
}

bool reachable(const std::string& url) {
  if (stopRequested()) return false;
  if (current ? current->reached : reachedOutside) return true;
  if (current && current->unreachable && millis() - current->unreachableAt < RETRY_AFTER_MS) return false;

  Address server;
  // The request reports a malformed address better than this can.
  if (!parseAddress(url, server)) return true;
  const uint32_t started = millis();
  Endpoint endpoint;
  const bool resolved = resolve(server, started, endpoint);
  const bool connected = resolved && connects(endpoint, started);
  const auto elapsed = static_cast<unsigned>(millis() - started);
  if (current) {
    current->reached = connected;
    current->unreachable = !connected;
    current->unreachableAt = millis();
  } else {
    reachedOutside = connected;
  }
  if (connected) {
    LOG_DBG("BookOrbit", "Server reached in %u ms", elapsed);
  } else if (current && current->stopped_) {
    LOG_INF("BookOrbit", "Stopped while reaching the server (%u ms)", elapsed);
  } else {
    LOG_ERR("BookOrbit", "Server %s:%u not reached in %u ms (%s)", server.host.c_str(), server.port, elapsed,
            resolved ? "no connection" : "name not resolved");
  }
  return connected;
}

void lost() {
  if (current) {
    current->reached = false;
  } else {
    reachedOutside = false;
  }
}

bool parseAddress(const std::string& url, Address& out) {
  size_t start = 0;
  if (url.compare(0, 8, "https://") == 0) {
    start = 8;
    out.port = 443;
  } else if (url.compare(0, 7, "http://") == 0) {
    start = 7;
    out.port = 80;
  } else {
    return false;
  }
  std::string authority = url.substr(start, url.find_first_of("/?#", start) - start);
  const size_t at = authority.rfind('@');
  if (at != std::string::npos) authority.erase(0, at + 1);

  size_t portAt;
  if (!authority.empty() && authority[0] == '[') {
    const size_t end = authority.find(']');
    if (end == std::string::npos) return false;
    out.host = authority.substr(1, end - 1);
    portAt = end + 1;
  } else {
    portAt = authority.find(':');
    out.host = authority.substr(0, portAt);
  }
  if (portAt < authority.size() && authority[portAt] == ':') {
    const char* digits = authority.c_str() + portAt + 1;
    char* end = nullptr;
    const unsigned long port = strtoul(digits, &end, 10);
    if (end == digits || *end != '\0' || port == 0 || port > 65535) return false;
    out.port = static_cast<uint16_t>(port);
  }
  return !out.host.empty();
}

}  // namespace BookOrbitServer
