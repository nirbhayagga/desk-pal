// Colors, the heart, and outlined text. The drawing helpers take any target with
// fillRect (the screen, a sprite, or a Canvas), so the same art works in all of them.
#pragma once
#include <Arduino.h>

constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}

constexpr uint16_t C_BG = rgb(43, 29, 58);        // night purple
constexpr uint16_t C_PANEL = rgb(64, 46, 88);     // menu buttons
constexpr uint16_t C_TEXT = rgb(251, 233, 208);   // cream
constexpr uint16_t C_DIM = rgb(196, 180, 222);    // lavender
constexpr uint16_t C_PINK = rgb(255, 122, 162);
constexpr uint16_t C_YELLOW = rgb(255, 210, 90);
constexpr uint16_t C_RAIN = rgb(130, 185, 255);
constexpr uint16_t C_GRASS = rgb(95, 168, 107);
constexpr uint16_t C_OUTLINE = rgb(28, 18, 42);   // around text drawn over the sky

// One string per row; every character other than '.' is drawn in `color`.
template <class G>
void drawArt(G &g, int x, int y, int scale, const char *const *rows, int n, uint16_t color) {
  for (int r = 0; r < n; r++)
    for (int c = 0; rows[r][c]; c++)
      if (rows[r][c] != '.') g.fillRect(x + c * scale, y + r * scale, scale, scale, color);
}

static const char *const HEART[] = {
  ".XX.XX.",
  "XXXXXXX",
  "XXXXXXX",
  ".XXXXX.",
  "..XXX..",
  "...X...",
};
static const int HEART_ROWS = 6;

template <class G>
void drawHeartOutlined(G &g, int x, int y, int scale, uint16_t color) {
  for (int d = 0; d < 4; d++)
    drawArt(g, x + (d == 0 ? -1 : d == 1 ? 1 : 0), y + (d == 2 ? -1 : d == 3 ? 1 : 0), scale, HEART, HEART_ROWS, C_OUTLINE);
  drawArt(g, x, y, scale, HEART, HEART_ROWS, color);
}

// Text with a dark outline, readable on any sky. G is a TFT_eSprite (or TFT_eSPI).
template <class G>
void outlinedText(G &g, const char *s, int x, int y, int size, uint16_t color, uint16_t outline = C_OUTLINE) {
  g.setTextSize(size);
  const int o = size >= 5 ? 2 : 1;
  g.setTextColor(outline);
  for (int dy = -o; dy <= o; dy += o)
    for (int dx = -o; dx <= o; dx += o) {
      if (!dx && !dy) continue;
      g.setCursor(x + dx, y + dy);
      g.print(s);
    }
  g.setTextColor(color);
  g.setCursor(x, y);
  g.print(s);
}
