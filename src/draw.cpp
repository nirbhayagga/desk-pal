#define PROPS_DATA
#include "draw.h"
#include "pack.h"

namespace {

uint16_t pal[sizeof PROP_PAL / sizeof PROP_PAL[0]];
bool ready = false;

void init() {
  for (unsigned i = 0; i < sizeof pal / sizeof pal[0]; i++) pal[i] = swap16(PROP_PAL[i]);
  ready = true;
}

}  // namespace

void putProp(const Canvas &c, PropId id, int x, int y, bool flip, int scale) {
  if (!ready) init();
  if (id == PROP_COUNT) return;
  if (id > PROP_COUNT && id - PROP_COUNT - 1 >= assets::extras()) return;
  PropImg im;
  if (id > PROP_COUNT) {  // something the pack adds (propExtra)
    const assets::Extra &e = assets::extra(id - PROP_COUNT - 1);
    im = {e.w, e.h, e.ax, e.ay, assets::extraPx(id - PROP_COUNT - 1)};
  } else {
    im = PROPS[id];
  }
  uint8_t w, h;
  int8_t ax, ay;
  const uint8_t *px;
  if (id < PROP_COUNT && assets::propOverride(id, w, h, ax, ay, px)) im = {w, h, ax, ay, px};  // the pack's own version
  for (int r = 0; r < im.h; r++) {
    const uint8_t *row = im.px + r * im.w;
    for (int col = 0; col < im.w; col++) {
      const uint8_t i = row[col];
      if (!i) continue;
      const int lx = flip ? im.ax - col : col - im.ax;
      c.block(x + lx * scale, y + (r - im.ay) * scale, scale, scale, pal[i]);
    }
  }
}

void propBlink(bool phase) {
  if (!ready) init();
  pal[PROP_BLINK1] = swap16(PROP_PAL[phase ? PROP_BLINK2 : PROP_BLINK1]);
  pal[PROP_BLINK2] = swap16(PROP_PAL[phase ? PROP_BLINK1 : PROP_BLINK2]);
}
