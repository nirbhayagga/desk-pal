#include "seal.h"

#include <esp_random.h>
#include <string.h>

namespace {

const uint8_t MAGIC[4] = {'D', 'P', 'H', 1};

// ---- SHA-256 (FIPS 180-4) ----

const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
    0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
    0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
    0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
    0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
    0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

struct Sha {
  uint32_t h[8];
  uint8_t buf[64];
  uint32_t len;
};

uint32_t ror(uint32_t v, int n) { return v >> n | v << (32 - n); }

void block(Sha &s, const uint8_t *p) {
  uint32_t w[64], v[8];
  for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[i * 4] << 24 | p[i * 4 + 1] << 16 | p[i * 4 + 2] << 8 | p[i * 4 + 3];
  for (int i = 16; i < 64; i++)
    w[i] = w[i - 16] + (ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ w[i - 2] >> 10);
  memcpy(v, s.h, sizeof v);
  for (int i = 0; i < 64; i++) {
    const uint32_t a = v[7] + (ror(v[4], 6) ^ ror(v[4], 11) ^ ror(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + K[i] + w[i];
    const uint32_t b = (ror(v[0], 2) ^ ror(v[0], 13) ^ ror(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
    memmove(v + 1, v, 7 * sizeof v[0]);
    v[4] += a;
    v[0] = a + b;
  }
  for (int i = 0; i < 8; i++) s.h[i] += v[i];
}

void start(Sha &s) {
  static const uint32_t H[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  memcpy(s.h, H, sizeof H);
  s.len = 0;
}

void add(Sha &s, const uint8_t *p, size_t n) {
  for (size_t i = 0; i < n; i++) {
    s.buf[s.len++ % 64] = p[i];
    if (s.len % 64 == 0) block(s, s.buf);
  }
}

void finish(Sha &s, uint8_t out[32]) {
  const uint32_t bits = s.len * 8;
  uint8_t b = 0x80;
  add(s, &b, 1);
  b = 0;
  while (s.len % 64 != 60) add(s, &b, 1);  // the length's upper half is always 0 here
  const uint8_t e[4] = {(uint8_t)(bits >> 24), (uint8_t)(bits >> 16), (uint8_t)(bits >> 8), (uint8_t)bits};
  add(s, e, 4);
  for (int i = 0; i < 32; i++) out[i] = s.h[i / 4] >> (24 - i % 4 * 8);
}

// ---- HMAC (RFC 2104); the key's two blocks are hashed once ----

struct Mac {
  Sha in, out;
};

void macKey(Mac &m, const uint8_t *key, size_t n) {
  uint8_t k[64] = {}, p[64];
  if (n > 64) {
    start(m.in);
    add(m.in, key, n);
    finish(m.in, k);
  } else {
    memcpy(k, key, n);
  }
  for (int i = 0; i < 64; i++) p[i] = k[i] ^ 0x36;
  start(m.in);
  add(m.in, p, 64);
  for (int i = 0; i < 64; i++) p[i] = k[i] ^ 0x5c;
  start(m.out);
  add(m.out, p, 64);
}

void mac(const Mac &m, const uint8_t *p, size_t n, uint8_t out[32]) {
  Sha s = m.in;
  add(s, p, n);
  finish(s, out);
  s = m.out;
  add(s, out, 32);
  finish(s, out);
}

// ---- ChaCha20 (RFC 8439) ----

uint32_t le(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

void quarter(uint32_t *x, int a, int b, int c, int d) {
  x[a] += x[b], x[d] = ror(x[d] ^ x[a], 16);
  x[c] += x[d], x[b] = ror(x[b] ^ x[c], 20);
  x[a] += x[b], x[d] = ror(x[d] ^ x[a], 24);
  x[c] += x[d], x[b] = ror(x[b] ^ x[c], 25);
}

void chacha(const uint8_t key[32], const uint8_t nonce[12], uint32_t counter, uint8_t *p, size_t n) {
  uint32_t s[16] = {0x61707865, 0x3320646e, 0x79622d32, 0x6b206574}, x[16];
  for (int i = 0; i < 8; i++) s[4 + i] = le(key + i * 4);
  for (int i = 0; i < 3; i++) s[13 + i] = le(nonce + i * 4);
  for (size_t at = 0; at < n; at += 64) {
    s[12] = counter++;
    memcpy(x, s, sizeof x);
    for (int r = 0; r < 10; r++) {
      quarter(x, 0, 4, 8, 12), quarter(x, 1, 5, 9, 13), quarter(x, 2, 6, 10, 14), quarter(x, 3, 7, 11, 15);
      quarter(x, 0, 5, 10, 15), quarter(x, 1, 6, 11, 12), quarter(x, 2, 7, 8, 13), quarter(x, 3, 4, 9, 14);
    }
    for (size_t i = 0; i < 64 && at + i < n; i++) p[at + i] ^= (x[i / 4] + s[i / 4]) >> (i % 4 * 8);
  }
}

void pbkdf2(const uint8_t *pass, size_t n, const uint8_t *salt, size_t sn, int rounds, uint8_t *out, int blocks) {
  Mac m;
  macKey(m, pass, n);
  uint8_t first[64], u[32];
  memcpy(first, salt, sn);
  for (int b = 1; b <= blocks; b++, out += 32) {
    const uint8_t be[4] = {0, 0, 0, (uint8_t)b};
    memcpy(first + sn, be, 4);
    mac(m, first, sn + 4, u);
    memcpy(out, u, 32);
    for (int r = 1; r < rounds; r++) {
      mac(m, u, 32, u);
      for (int i = 0; i < 32; i++) out[i] ^= u[i];
    }
  }
}

}  // namespace

void seal::keyFrom(const char *code, Key &out) {
  static const char SALT[] = "desk pal house 1";
  uint8_t k[64];
  pbkdf2((const uint8_t *)code, strlen(code), (const uint8_t *)SALT, sizeof SALT - 1, 1000, k, 2);
  memcpy(out.enc, k, 32);
  memcpy(out.mac, k + 32, 32);
}

size_t seal::lock(const Key &k, uint8_t *buf, size_t n) {
  memcpy(buf, MAGIC, 4);
  esp_fill_random(buf + 4, 12);
  chacha(k.enc, buf + 4, 1, buf + FRONT, n);
  Mac m;
  macKey(m, k.mac, 32);
  uint8_t tag[32];
  mac(m, buf, FRONT + n, tag);
  memcpy(buf + FRONT + n, tag, BACK);
  return FRONT + n + BACK;
}

bool seal::looksRight(const uint8_t *buf, size_t len) { return len > FRONT + BACK && !memcmp(buf, MAGIC, 4); }

bool seal::open(const Key &k, uint8_t *buf, size_t len, size_t &n) {
  if (!looksRight(buf, len)) return false;
  n = len - FRONT - BACK;
  Mac m;
  macKey(m, k.mac, 32);
  uint8_t tag[32], diff = 0;
  mac(m, buf, FRONT + n, tag);
  for (size_t i = 0; i < BACK; i++) diff |= tag[i] ^ buf[FRONT + n + i];
  if (diff) return false;
  chacha(k.enc, buf + 4, 1, buf + FRONT, n);
  return true;
}

bool seal::test() {
  uint8_t h[64], want[32];
  auto hex = [&](const char *s) {
    for (int i = 0; i < 32 && s[i * 2]; i++) {
      auto d = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
      want[i] = d(s[i * 2]) << 4 | d(s[i * 2 + 1]);
    }
  };
  Sha s;
  start(s);
  add(s, (const uint8_t *)"abc", 3);
  finish(s, h);
  hex("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  bool ok = !memcmp(h, want, 32);
  Mac m;  // RFC 4231, case 2
  macKey(m, (const uint8_t *)"Jefe", 4);
  mac(m, (const uint8_t *)"what do ya want for nothing?", 28, h);
  hex("5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
  ok &= !memcmp(h, want, 32);
  uint8_t key[32], nonce[12] = {0, 0, 0, 9, 0, 0, 0, 0x4a, 0, 0, 0, 0};  // RFC 8439, 2.3.2: the first 32 bytes of the block
  for (int i = 0; i < 32; i++) key[i] = i;
  memset(h, 0, sizeof h);
  chacha(key, nonce, 1, h, 64);
  hex("10f1e7e4d13b5915500fdd1fa32071c4c7d1f4c733c068030422aa9ac3d46c4e");
  ok &= !memcmp(h, want, 32);
  pbkdf2((const uint8_t *)"password", 8, (const uint8_t *)"salt", 4, 2, h, 1);
  hex("ae4d0c95af6b46d32d0adff928f06dd02a303f8ef3c251dfd6e2d85a95474c43");
  return ok && !memcmp(h, want, 32);
}
