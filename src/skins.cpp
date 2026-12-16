#include "skins.h"

#include <Arduino.h>
#include <esp_rom_crc.h>
#include <miniz.h>  // the ESP32's ROM inflater
#include "draw.h"
#include "pack.h"

namespace {

constexpr int PX_W = 32, PX_H = 38, FRAME_BYTES = PX_W * PX_H / 2;

// Recently drawn frames, decompressed. A frame shows for 100-900 ms, so each is unpacked once
// and drawn many times; eight slots cover the pet, its reference frames and friends visiting.
struct Slot {
  int16_t pet = -1, index = -1;
  uint32_t used = 0;
  uint8_t px[FRAME_BYTES];
};
Slot cache[8];
uint32_t tick = 0;
tinfl_decompressor inflater;  // about 11 KB: kept off the stack
uint8_t work[2 * FRAME_BYTES];  // the reference frame, then the frame inflated after it

const uint8_t *pixels(int s, int index) {
  for (Slot &c : cache)
    if (c.pet == s && c.index == index) {
      c.used = ++tick;
      return c.px;
    }
  // Most frames were compressed against an earlier one (pack.h), which goes right before it so
  // the inflater can copy from it. References are always earlier frames, at most two deep.
  const int ref = assets::frameRef(s, index);
  if (ref >= 0) memcpy(work, pixels(s, ref), FRAME_BYTES);
  Slot *slot = &cache[0];
  for (Slot &c : cache)
    if (c.used < slot->used) slot = &c;
  size_t len = 0;
  const uint8_t *src = assets::frame(s, index, len);
  uint8_t *out = ref >= 0 ? work + FRAME_BYTES : work;
  size_t outLen = FRAME_BYTES;
  tinfl_init(&inflater);
  const tinfl_status st = tinfl_decompress(&inflater, src, &len, work, out, &outLen, TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
  if (st != TINFL_STATUS_DONE || outLen != FRAME_BYTES) memset(out, 0, FRAME_BYTES);  // draws nothing rather than garbage
  memcpy(slot->px, out, FRAME_BYTES);
  slot->pet = s;
  slot->index = index;
  slot->used = ++tick;
  return slot->px;
}

int frameIndex(int s, Act a, int i) {
  const assets::Anim &an = assets::pet(s).anims[a];
  return an.first + constrain(i, 0, an.count - 1);
}

}  // namespace

uint32_t skinVerify() {
  uint32_t crc = 0;
  for (int s = 0; s < assets::pets(); s++)
    for (int f = 0; f < assets::pet(s).frames; f++) crc = esp_rom_crc32_le(crc, pixels(s, f), FRAME_BYTES);
  return crc;
}

int skinCount() { return assets::pets(); }
const char *skinName(int s) { return assets::pet(s).name; }
const char *skinNick(int s) { return assets::pet(s).nick; }
const char *skinGroup(int s) { return assets::pet(s).group; }
uint32_t skinId(int s) { return assets::pet(s).id; }
int skinLines(int s) { return assets::pet(s).lines; }
const char *skinLine(int s, int k) { return assets::line(s, k); }
bool skinTalk(int s, int with, const char *&first, const char *&reply) {
  const uint32_t id = skinId(with);
  uint32_t w;
  int n = 0, pick = -1;
  const char *a, *b;
  for (int k = 0; assets::talk(s, k, w, a, b); k++)
    if (w == id && random(++n) == 0) pick = k;
  return pick >= 0 && assets::talk(s, pick, w, first, reply);
}
int skinW() { return PX_W * PET_SCALE; }
int skinH() { return PX_H * PET_SCALE; }
bool skinNoScarf(int s) { return assets::pet(s).flags & 1; }
bool skinPerson(int s) { return assets::pet(s).flags & 2; }
int skinFrames(int s, Act a) { return assets::pet(s).anims[a].count; }

uint16_t skinMs(int s, Act a, int i) {
  if (a == ACT_LOOK) return 0;
  return assets::pet(s).anims[a].ms[constrain(i, 0, 8)];
}

int skinLookFrame(int dir16) { return 1 + ((dir16 + 1) / 2) % 8; }  // frame 0 looks straight ahead

void skinDraw(int s, Act a, int i, bool flip, uint16_t *buf, int bw, int bh, int x, int y) {
  const uint8_t *src = pixels(s, frameIndex(s, a, i));
  uint16_t pal[16];
  const assets::Pet &pt = assets::pet(s);
  for (int k = 0; k < 16; k++) pal[k] = swap16(pt.pal[k]);
  for (int r = 0; r < PX_H; r++) {
    for (int c = 0; c < PX_W; c++) {
      const uint8_t byte = src[(r * PX_W + c) >> 1];
      const uint8_t idx = (c & 1) ? (byte & 15) : (byte >> 4);
      if (!idx) continue;
      const int px = x + (flip ? PX_W - 1 - c : c) * PET_SCALE, py = y + r * PET_SCALE;
      for (int dy = 0; dy < PET_SCALE; dy++) {
        const int yy = py + dy;
        if (yy < 0 || yy >= bh) continue;
        for (int dx = 0; dx < PET_SCALE; dx++) {
          const int xx = px + dx;
          if (xx >= 0 && xx < bw) buf[yy * bw + xx] = pal[idx];
        }
      }
    }
  }
}

PetPoints skinPoints(int s, Act a, int i, bool flip) {
  const int8_t *v = assets::anchors(s, frameIndex(s, a, i));
  PetPoints p{v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10]};
  if (flip) {
    const int m = PX_W - 1, l = p.eyeL;
    p.headX = m - p.headX;
    p.eyeL = m - 1 - p.eyeR;  // eyes are 2 pixels wide
    p.eyeR = m - 1 - l;
    p.neckX = m - p.neckX;
    p.handX = m - p.handX;
    p.midX = m - p.midX;
  }
  return p;
}
