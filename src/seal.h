// Locks the small packets two boards send each other (house.h) with a key made from their house
// code, so nobody else on the Wi-Fi can read them or make them up: ChaCha20 (RFC 8439) to encrypt,
// then HMAC-SHA256 over the result. Plain C++, so the desktop app has the same code.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace seal {

struct Key {
  uint8_t enc[32], mac[32];
};
constexpr size_t FRONT = 16, BACK = 16;  // a packet: 4 bytes of magic, a 12-byte nonce, the text, a 16-byte tag

void keyFrom(const char *code, Key &out);  // PBKDF2-HMAC-SHA256; takes about a tenth of a second on the board
// The text (n bytes) is already at buf + FRONT, with BACK bytes of room after it. Returns the packet's size.
size_t lock(const Key &k, uint8_t *buf, size_t n);
bool looksRight(const uint8_t *buf, size_t len);  // one of these packets, whatever its key
// Checks and decrypts in place; the text is at buf + FRONT. False: another key, damaged, or not ours.
bool open(const Key &k, uint8_t *buf, size_t len, size_t &n);
bool test();  // the published test vectors (serial "house test")

}  // namespace seal
