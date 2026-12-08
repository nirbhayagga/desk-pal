// The other board of a house (src/house.h) over this computer's network: src/houseudp.cpp with the
// computer's sockets. Scripted runs (--headless) stay off the network, except with
// DESK_HOUSE_PORTS=A:B,C for testing several copies on one computer: this one is at 127.0.0.1:A and
// the others at :B and :C (and a copy is known by its port).
#include "houseudp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "host.h"

#if defined(__EMSCRIPTEN__)  // a web page can't

bool houseudp::open(uint16_t) { return false; }
void houseudp::close() {}
int houseudp::receive(uint8_t *, size_t, uint32_t &) { return -1; }
void houseudp::send(uint32_t, const uint8_t *, size_t) {}

#else

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET Sock;
static const Sock NONE = INVALID_SOCKET;
static void shut(Sock s) { closesocket(s); }
static void dontWait(Sock s) {
  u_long yes = 1;
  ioctlsocket(s, FIONBIO, &yes);
}
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int Sock;
static const Sock NONE = -1;
static void shut(Sock s) { ::close(s); }
static void dontWait(Sock s) { fcntl(s, F_SETFL, fcntl(s, F_GETFL) | O_NONBLOCK); }
#endif

static Sock sock = NONE;
static int port_ = 0, others[3];  // others: in a test, the other copies' ports
static int here = 0;              // how many of those

bool houseudp::open(uint16_t port) {
  close();
  const char *test = getenv("DESK_HOUSE_PORTS");
  here = test ? sscanf(test, "%d:%d,%d,%d", &port_, &others[0], &others[1], &others[2]) - 1 : 0;
  if (here <= 0) here = 0, port_ = port;
  if (!here && host::isHeadless()) return false;
#if defined(_WIN32)
  static bool started = false;
  WSADATA w;
  if (!started && WSAStartup(MAKEWORD(2, 2), &w) != 0) return false;
  started = true;
#endif
  sock = socket(AF_INET, SOCK_DGRAM, 0);
  if (sock == NONE) return false;
  int yes = 1;
  setsockopt(sock, SOL_SOCKET, SO_BROADCAST, (const char *)&yes, sizeof yes);
  dontWait(sock);
  sockaddr_in a = {};
  a.sin_family = AF_INET;
  a.sin_port = htons((uint16_t)port_);
  a.sin_addr.s_addr = htonl(here ? INADDR_LOOPBACK : INADDR_ANY);
  if (bind(sock, (sockaddr *)&a, sizeof a) == 0) return true;
  close();
  return false;
}

void houseudp::close() {
  if (sock != NONE) shut(sock);
  sock = NONE;
}

int houseudp::receive(uint8_t *buf, size_t max, uint32_t &from) {
  if (sock == NONE) return -1;
  sockaddr_in a = {};
  socklen_t len = sizeof a;
  const int n = (int)recvfrom(sock, (char *)buf, (int)max, 0, (sockaddr *)&a, &len);
  from = here ? ntohs(a.sin_port) : a.sin_addr.s_addr;
  return n > 0 ? n : -1;
}

void houseudp::send(uint32_t to, const uint8_t *buf, size_t n) {
  if (sock == NONE) return;
  sockaddr_in a = {};
  a.sin_family = AF_INET;
  a.sin_port = htons((uint16_t)port_);
  a.sin_addr.s_addr = here ? htonl(INADDR_LOOPBACK) : to ? to : htonl(INADDR_BROADCAST);
  if (!here) sendto(sock, (const char *)buf, (int)n, 0, (sockaddr *)&a, sizeof a);
  for (int i = 0; i < here; i++) {
    if (to && (int)to != others[i]) continue;
    a.sin_port = htons((uint16_t)others[i]);
    sendto(sock, (const char *)buf, (int)n, 0, (sockaddr *)&a, sizeof a);
  }
}

#endif
