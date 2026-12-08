// How packets get from one board to the other (house.h): UDP on the Wi-Fi they're both on. The
// packets are locked and numbered before they get here, so another way to carry them (a relay on
// the internet, for boards in different homes) only has to replace these four.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace houseudp {

bool open(uint16_t port);
void close();
int receive(uint8_t *buf, size_t max, uint32_t &from);  // a packet's size, or -1; from: where to answer
void send(uint32_t to, const uint8_t *buf, size_t n);   // to 0: everyone on the network

}  // namespace houseudp
