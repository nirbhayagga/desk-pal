// Drawing into a 16-bit sprite buffer, and the generated props (hats, decorations, weather icons).
#pragma once
#include <stdint.h>
#include "pixel_props.h"

inline uint16_t swap16(uint16_t v) { return (uint16_t)((v >> 8) | (v << 8)); }

// A TFT_eSprite's 16-bit buffer. The sprite keeps colors byte-swapped: block() takes them
// that way, fillRect() takes normal RGB565 (so art.h's helpers can draw here too).
struct Canvas {
  uint16_t *p;
  int w, h;
  int cx0 = 0, cy0 = 0, cx1 = 1 << 14, cy1 = 1 << 14;  // drawing stays inside this box (a window, indoors)
  Canvas clipped(int x0, int y0, int x1, int y1) const {
    Canvas c = *this;
    c.cx0 = x0, c.cy0 = y0, c.cx1 = x1, c.cy1 = y1;
    return c;
  }
  void block(int x, int y, int bw, int bh, uint16_t swapped) const {
    const int lx = cx0 > 0 ? cx0 : 0, ly = cy0 > 0 ? cy0 : 0, rx = cx1 < w ? cx1 : w, ry = cy1 < h ? cy1 : h;
    const int x0 = x < lx ? lx : x, y0 = y < ly ? ly : y;
    const int x1 = x + bw > rx ? rx : x + bw, y1 = y + bh > ry ? ry : y + bh;
    for (int yy = y0; yy < y1; yy++) {
      uint16_t *row = p + yy * w;
      for (int xx = x0; xx < x1; xx++) row[xx] = swapped;
    }
  }
  void fillRect(int x, int y, int bw, int bh, uint16_t color) const { block(x, y, bw, bh, swap16(color)); }
};

// Draws a prop at `scale` with its anchor pixel's top-left corner at (x, y); flip mirrors it around the anchor.
inline PropId propExtra(int i) { return (PropId)(PROP_COUNT + 1 + i); }  // the pack's i-th extra (pack.h), for putProp
void putProp(const Canvas &c, PropId id, int x, int y, bool flip = false, int scale = 2);
void propBlink(bool phase);  // swaps the two blinking colors (tree lights, candles, the pumpkin's face)
