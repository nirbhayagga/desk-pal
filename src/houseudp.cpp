// The board's side (the desktop app has its own: desktop/houseudp_desk.cpp). Plain sockets:
// Arduino's WiFiUDP allocates a buffer every time it's asked whether something came.
#include "houseudp.h"

#include <lwip/sockets.h>
#include <string.h>

namespace {
int sock = -1;
uint16_t port = 0;
}  // namespace

bool houseudp::open(uint16_t p) {
  close();
  port = p;
  sock = socket(AF_INET, SOCK_DGRAM, 0);
  if (sock < 0) return false;
  int yes = 1;
  setsockopt(sock, SOL_SOCKET, SO_BROADCAST, &yes, sizeof yes);
  sockaddr_in a = {};
  a.sin_family = AF_INET;
  a.sin_port = htons(p);
  a.sin_addr.s_addr = INADDR_ANY;
  if (bind(sock, (sockaddr *)&a, sizeof a) == 0) return true;
  close();
  return false;
}

void houseudp::close() {
  if (sock >= 0) ::close(sock);
  sock = -1;
}

int houseudp::receive(uint8_t *buf, size_t max, uint32_t &from) {
  if (sock < 0) return -1;
  sockaddr_in a = {};
  socklen_t len = sizeof a;
  const int n = recvfrom(sock, buf, max, MSG_DONTWAIT, (sockaddr *)&a, &len);
  from = a.sin_addr.s_addr;
  return n > 0 ? n : -1;
}

void houseudp::send(uint32_t to, const uint8_t *buf, size_t n) {
  if (sock < 0) return;
  sockaddr_in a = {};
  a.sin_family = AF_INET;
  a.sin_port = htons(port);
  a.sin_addr.s_addr = to ? to : INADDR_BROADCAST;
  sendto(sock, buf, n, MSG_DONTWAIT, (sockaddr *)&a, sizeof a);
}
