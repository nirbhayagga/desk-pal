#include "text.h"

#include <stdint.h>
#include <string.h>

namespace {

struct Map {
  uint16_t cp;  // Unicode code point
  uint8_t screen;
};
// Code page 437's accented letters and the punctuation Spanish uses.
const Map MAP[] = {{0xE1, 0xA0}, {0xE9, 0x82}, {0xED, 0xA1}, {0xF3, 0xA2}, {0xFA, 0xA3}, {0xF1, 0xA4}, {0xD1, 0xA5},
                   {0xFC, 0x81}, {0xDC, 0x9A}, {0xBF, 0xA8}, {0xA1, 0xAD}, {0xC9, 0x90}, {0xE4, 0x84}, {0xF6, 0x94},
                   {0xC4, 0x8E}, {0xD6, 0x99}, {0xE7, 0x87}, {0xC7, 0x80}, {0xE8, 0x8A}, {0xEA, 0x88}, {0xEB, 0x89},
                   {0xE0, 0x85}, {0xE2, 0x83}, {0xE5, 0x86}, {0xEF, 0x8B}, {0xEE, 0x8C}, {0xEC, 0x8D}, {0xF4, 0x93},
                   {0xF2, 0x95}, {0xFB, 0x96}, {0xF9, 0x97}, {0xFF, 0x98}};

void put(char *out, size_t n, size_t &k, const char *s) {
  for (; *s && k + 1 < n; s++) out[k++] = *s;
}

}  // namespace

void toScreen(const char *in, char *out, size_t n) {
  size_t k = 0;
  const uint8_t *s = (const uint8_t *)in;
  while (*s && k + 1 < n) {
    uint32_t cp = *s;
    int len = 1;
    if (cp >= 0xF0) cp &= 0x07, len = 4;
    else if (cp >= 0xE0) cp &= 0x0F, len = 3;
    else if (cp >= 0xC0) cp &= 0x1F, len = 2;
    for (int i = 1; i < len; i++) {
      if ((s[i] & 0xC0) != 0x80) {  // broken UTF-8: skip the lead byte
        len = 1;
        cp = '?';
        break;
      }
      cp = (cp << 6) | (s[i] & 0x3F);
    }
    s += len;
    if (cp == '\n' || (cp >= 32 && cp < 127)) {
      out[k++] = (char)cp;
      continue;
    }
    if (cp == 0x2018 || cp == 0x2019) out[k++] = '\'';
    else if (cp == 0x201C || cp == 0x201D) out[k++] = '"';
    else if (cp == 0x2013 || cp == 0x2014) out[k++] = '-';
    else if (cp == 0x2026) put(out, n, k, "...");
    else if (cp == 0x2764 || cp == 0x2665 || (cp >= 0x1F493 && cp <= 0x1F49F)) put(out, n, k, "<3");
    else if (cp == 0xC1 || cp == 0xCD || cp == 0xD3 || cp == 0xDA) out[k++] = cp == 0xC1 ? 'A' : cp == 0xCD ? 'I' : cp == 0xD3 ? 'O' : 'U';
    else
      for (const Map &m : MAP)
        if (m.cp == cp) {
          out[k++] = (char)m.screen;
          break;
        }
  }
  out[k] = 0;
}

void toUtf8(const char *in, char *out, size_t n) {
  size_t k = 0;
  for (const uint8_t *s = (const uint8_t *)in; *s && k + 1 < n; s++) {
    if (*s < 128) {
      out[k++] = (char)*s;
      continue;
    }
    for (const Map &m : MAP)
      if (m.screen == *s && k + 2 < n) {
        out[k++] = (char)(0xC0 | (m.cp >> 6));
        out[k++] = (char)(0x80 | (m.cp & 0x3F));
        break;
      }
  }
  out[k] = 0;
}
