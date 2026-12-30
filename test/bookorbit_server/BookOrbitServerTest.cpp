#include <arpa/inet.h>
#include <gtest/gtest.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <string>

#include "BookOrbitServer.h"

namespace {
uint32_t skippedMs = 0;

// A local port: it refuses connections until start().
class LocalServer {
 public:
  LocalServer() {
    open();
    socklen_t length = sizeof(address);
    EXPECT_EQ(getsockname(fd, reinterpret_cast<sockaddr*>(&address), &length), 0);
    // Not only bound: macOS leaves connections to such a port unanswered instead of refusing them.
    close(fd);
    fd = -1;
  }
  ~LocalServer() {
    if (fd >= 0) close(fd);
  }

  void start() {
    open();
    EXPECT_EQ(listen(fd, 8), 0);
  }
  std::string url() const { return "http://127.0.0.1:" + std::to_string(ntohs(address.sin_port)) + "/api"; }

 private:
  void open() {
    fd = socket(AF_INET, SOCK_STREAM, 0);
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    EXPECT_EQ(bind(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)), 0);
  }

  int fd = -1;
  sockaddr_in address = {};
};

struct Stop {
  bool now = false;
  int polls = 0;
  static bool check(void* context) {
    auto& self = *static_cast<Stop*>(context);
    ++self.polls;
    return self.now;
  }
};

std::string parsed(const std::string& url) {
  BookOrbitServer::Address address;
  if (!BookOrbitServer::parseAddress(url, address)) return "none";
  return address.host + " " + std::to_string(address.port);
}
}  // namespace

uint32_t millis() {
  using namespace std::chrono;
  static const auto start = steady_clock::now();
  return static_cast<uint32_t>(duration_cast<milliseconds>(steady_clock::now() - start).count()) + skippedMs;
}

TEST(BookOrbitServer, ParsesTheAddressAUrlConnectsTo) {
  EXPECT_EQ(parsed("https://books.example.org/api/v1?a=b:c"), "books.example.org 443");
  EXPECT_EQ(parsed("http://192.168.1.38"), "192.168.1.38 80");
  EXPECT_EQ(parsed("https://192.168.1.38:8445/api"), "192.168.1.38 8445");
  EXPECT_EQ(parsed("http://user:secret@nas.local:3000/"), "nas.local 3000");
  EXPECT_EQ(parsed("http://[fe80::1]:8080/x"), "fe80::1 8080");
  EXPECT_EQ(parsed("https://[fe80::1]"), "fe80::1 443");
  for (const char* url : {"", "books.example.org", "https://", "http://:80", "http://nas:0", "http://nas:70000",
                          "http://nas:12x", "http://nas:", "http://[fe80::1"}) {
    EXPECT_EQ(parsed(url), "none") << url;
  }
}

TEST(BookOrbitServer, ReachesAServerThatListens) {
  LocalServer server;
  server.start();
  Stop stop;
  BookOrbitServer::Operation operation(&Stop::check, &stop);
  EXPECT_TRUE(BookOrbitServer::reachable(server.url()));
}

TEST(BookOrbitServer, TakesAServerThatFailedToBeDownForAWhile) {
  LocalServer server;
  Stop stop;
  BookOrbitServer::Operation operation(&Stop::check, &stop);
  EXPECT_FALSE(BookOrbitServer::reachable(server.url()));
  server.start();
  EXPECT_FALSE(BookOrbitServer::reachable(server.url()));
  skippedMs += 15000;
  EXPECT_TRUE(BookOrbitServer::reachable(server.url()));
  EXPECT_FALSE(operation.stopped());
}

TEST(BookOrbitServer, ConnectsAgainOnlyOnceTheServerIsLost) {
  LocalServer down;
  LocalServer up;
  up.start();
  Stop stop;
  BookOrbitServer::Operation operation(&Stop::check, &stop);
  EXPECT_TRUE(BookOrbitServer::reachable(up.url()));
  // Not asked: the server has answered in this operation.
  EXPECT_TRUE(BookOrbitServer::reachable(down.url()));
  BookOrbitServer::lost();
  EXPECT_FALSE(BookOrbitServer::reachable(down.url()));
}

TEST(BookOrbitServer, StaysStoppedOnceStopped) {
  LocalServer server;
  server.start();
  Stop stop;
  BookOrbitServer::Operation operation(&Stop::check, &stop);
  EXPECT_FALSE(BookOrbitServer::stopRequested());
  stop.now = true;
  EXPECT_FALSE(BookOrbitServer::reachable(server.url()));
  EXPECT_TRUE(operation.stopped());
  stop.now = false;
  const int polls = stop.polls;
  EXPECT_TRUE(BookOrbitServer::stopRequested());
  EXPECT_EQ(stop.polls, polls);
}

TEST(BookOrbitServer, AnInnerOperationDoesNotStopTheOuterOne) {
  Stop outerStop;
  BookOrbitServer::Operation outer(&Stop::check, &outerStop);
  {
    Stop innerStop;
    innerStop.now = true;
    BookOrbitServer::Operation inner(&Stop::check, &innerStop);
    EXPECT_TRUE(BookOrbitServer::stopRequested());
  }
  EXPECT_FALSE(BookOrbitServer::stopRequested());
  EXPECT_FALSE(outer.stopped());
}

TEST(BookOrbitServer, HasNothingToStopItOutsideAnOperation) { EXPECT_FALSE(BookOrbitServer::stopRequested()); }
