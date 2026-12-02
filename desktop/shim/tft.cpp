// TFT_eSPI for the desktop build (TFT_eSPI.h). The shape and text routines follow TFT_eSPI 2.5's
// so they set the same pixels.
//
// Derived from TFT_eSPI, Copyright (c) 2023 Bodmer (https://github.com/Bodmer/TFT_eSPI), FreeBSD
// license, which includes Adafruit GFX code, Copyright (c) 2012 Adafruit Industries, BSD license.
// The full notices are in THIRD_PARTY_NOTICES.md.
#include "TFT_eSPI.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern const unsigned char *const deskFont;  // shim/glcdfont.cpp

namespace {
inline uint16_t swap16(uint16_t c) { return (uint16_t)((c >> 8) | (c << 8)); }
template <typename T>
inline void transpose(T &a, T &b) {
  T t = a;
  a = b;
  b = t;
}
}  // namespace

TFT_eSPI::TFT_eSPI(int16_t w, int16_t h) : _w(w), _h(h), _vpW(w), _vpH(h) {
  if (w && h) _buf = (uint16_t *)calloc((size_t)w * h, sizeof(uint16_t));
}

void TFT_eSPI::setRotation(uint8_t r) {
  if ((r & 1) != (_w > _h)) transpose(_w, _h);
  resetViewport();
}

void TFT_eSPI::setViewport(int32_t x, int32_t y, int32_t w, int32_t h, bool vpDatum) {
  _vpDatum = vpDatum;
  _xDatum = vpDatum ? x : 0;
  _yDatum = vpDatum ? y : 0;
  if (x < 0) w += x, x = 0;
  if (y < 0) h += y, y = 0;
  if (x + w > _w) w = _w - x;
  if (y + h > _h) h = _h - y;
  _vpOoB = w < 1 || h < 1;
  _vpX = x, _vpY = y, _vpW = x + w, _vpH = y + h;
}

void TFT_eSPI::resetViewport() {
  _vpDatum = _vpOoB = false;
  _xDatum = _yDatum = _vpX = _vpY = 0;
  _vpW = _w, _vpH = _h;
}

void TFT_eSPI::put(int32_t x, int32_t y, uint16_t color) { _buf[y * _w + x] = color; }
void TFT_eSPI::span(int32_t x, int32_t y, int32_t w, uint16_t color) {
  uint16_t *p = _buf + y * _w + x;
  while (w--) *p++ = color;
}
void TFT_eSprite::put(int32_t x, int32_t y, uint16_t color) { _buf[y * _w + x] = swap16(color); }
void TFT_eSprite::span(int32_t x, int32_t y, int32_t w, uint16_t color) {
  uint16_t *p = _buf + y * _w + x, c = swap16(color);
  while (w--) *p++ = c;
}

void TFT_eSPI::drawPixel(int32_t x, int32_t y, uint32_t color) {
  if (_vpOoB || !_buf) return;
  x += _xDatum, y += _yDatum;
  if (x < _vpX || y < _vpY || x >= _vpW || y >= _vpH) return;
  put(x, y, (uint16_t)color);
}

void TFT_eSPI::drawFastHLine(int32_t x, int32_t y, int32_t w, uint32_t color) {
  if (_vpOoB || !_buf) return;
  x += _xDatum, y += _yDatum;
  if (y < _vpY || x >= _vpW || y >= _vpH) return;
  if (x < _vpX) w += x - _vpX, x = _vpX;
  if (x + w > _vpW) w = _vpW - x;
  if (w < 1) return;
  span(x, y, w, (uint16_t)color);
}

void TFT_eSPI::drawFastVLine(int32_t x, int32_t y, int32_t h, uint32_t color) {
  if (_vpOoB || !_buf) return;
  x += _xDatum, y += _yDatum;
  if (x < _vpX || x >= _vpW || y >= _vpH) return;
  if (y < _vpY) h += y - _vpY, y = _vpY;
  if (y + h > _vpH) h = _vpH - y;
  for (int32_t i = 0; i < h; i++) put(x, y + i, (uint16_t)color);
}

void TFT_eSPI::fillRect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color) {
  if (_vpOoB || !_buf) return;
  x += _xDatum, y += _yDatum;
  if (x >= _vpW || y >= _vpH) return;
  if (x < _vpX) w += x - _vpX, x = _vpX;
  if (y < _vpY) h += y - _vpY, y = _vpY;
  if (x + w > _vpW) w = _vpW - x;
  if (y + h > _vpH) h = _vpH - y;
  if (w < 1 || h < 1) return;
  for (int32_t r = 0; r < h; r++) span(x, y + r, w, (uint16_t)color);
}

void TFT_eSPI::drawRect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color) {
  drawFastHLine(x, y, w, color);
  drawFastHLine(x, y + h - 1, w, color);
  drawFastVLine(x, y + 1, h - 2, color);
  drawFastVLine(x + w - 1, y + 1, h - 2, color);
}

void TFT_eSPI::drawLine(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t color) {
  const bool steep = abs(y1 - y0) > abs(x1 - x0);
  if (steep) transpose(x0, y0), transpose(x1, y1);
  if (x0 > x1) transpose(x0, x1), transpose(y0, y1);
  const int32_t dx = x1 - x0, dy = abs(y1 - y0);
  int32_t err = dx >> 1, ystep = y0 < y1 ? 1 : -1, xs = x0, dlen = 0;
  for (; x0 <= x1; x0++) {
    dlen++;
    err -= dy;
    if (err < 0) {
      if (steep) dlen == 1 ? drawPixel(y0, xs, color) : drawFastVLine(y0, xs, dlen, color);
      else dlen == 1 ? drawPixel(xs, y0, color) : drawFastHLine(xs, y0, dlen, color);
      dlen = 0;
      y0 += ystep;
      xs = x0 + 1;
      err += dx;
    }
  }
  if (dlen) steep ? drawFastVLine(y0, xs, dlen, color) : drawFastHLine(xs, y0, dlen, color);
}

void TFT_eSPI::drawCircle(int32_t x0, int32_t y0, int32_t r, uint32_t color) {
  if (r <= 0) return;
  int32_t f = 1 - r, ddF_y = -2 * r, ddF_x = 1, xs = -1, xe = 0, len = 0;
  bool first = true;
  do {
    while (f < 0) {
      ++xe;
      f += (ddF_x += 2);
    }
    f += (ddF_y += 2);
    if (xe - xs > 1) {
      if (first) {
        len = 2 * (xe - xs) - 1;
        drawFastHLine(x0 - xe, y0 + r, len, color);
        drawFastHLine(x0 - xe, y0 - r, len, color);
        drawFastVLine(x0 + r, y0 - xe, len, color);
        drawFastVLine(x0 - r, y0 - xe, len, color);
        first = false;
      } else {
        len = xe - xs++;
        drawFastHLine(x0 - xe, y0 + r, len, color);
        drawFastHLine(x0 - xe, y0 - r, len, color);
        drawFastHLine(x0 + xs, y0 - r, len, color);
        drawFastHLine(x0 + xs, y0 + r, len, color);
        drawFastVLine(x0 + r, y0 + xs, len, color);
        drawFastVLine(x0 + r, y0 - xe, len, color);
        drawFastVLine(x0 - r, y0 - xe, len, color);
        drawFastVLine(x0 - r, y0 + xs, len, color);
      }
    } else {
      ++xs;
      drawPixel(x0 - xe, y0 + r, color);
      drawPixel(x0 - xe, y0 - r, color);
      drawPixel(x0 + xs, y0 - r, color);
      drawPixel(x0 + xs, y0 + r, color);
      drawPixel(x0 + r, y0 + xs, color);
      drawPixel(x0 + r, y0 - xe, color);
      drawPixel(x0 - r, y0 - xe, color);
      drawPixel(x0 - r, y0 + xs, color);
    }
    xs = xe;
  } while (xe < --r);
}

void TFT_eSPI::drawCircleHelper(int32_t x0, int32_t y0, int32_t rr, uint8_t corner, uint32_t color) {
  if (rr <= 0) return;
  int32_t f = 1 - rr, ddF_x = 1, ddF_y = -2 * rr, xe = 0, xs = 0, len = 0;
  do {
    while (f < 0) {
      ++xe;
      f += (ddF_x += 2);
    }
    f += (ddF_y += 2);
    if (xe - xs == 1) {
      if (corner & 1) drawPixel(x0 - xe, y0 - rr, color), drawPixel(x0 - rr, y0 - xe, color);
      if (corner & 2) drawPixel(x0 + rr, y0 - xe, color), drawPixel(x0 + xs + 1, y0 - rr, color);
      if (corner & 4) drawPixel(x0 + xs + 1, y0 + rr, color), drawPixel(x0 + rr, y0 + xs + 1, color);
      if (corner & 8) drawPixel(x0 - rr, y0 + xs + 1, color), drawPixel(x0 - xe, y0 + rr, color);
    } else {
      len = xe - xs++;
      if (corner & 1) drawFastHLine(x0 - xe, y0 - rr, len, color), drawFastVLine(x0 - rr, y0 - xe, len, color);
      if (corner & 2) drawFastVLine(x0 + rr, y0 - xe, len, color), drawFastHLine(x0 + xs, y0 - rr, len, color);
      if (corner & 4) drawFastHLine(x0 + xs, y0 + rr, len, color), drawFastVLine(x0 + rr, y0 + xs, len, color);
      if (corner & 8) drawFastVLine(x0 - rr, y0 + xs, len, color), drawFastHLine(x0 - xe, y0 + rr, len, color);
    }
    xs = xe;
  } while (xe < rr--);
}

void TFT_eSPI::fillCircle(int32_t x0, int32_t y0, int32_t r, uint32_t color) {
  int32_t x = 0, dx = 1, dy = r + r, p = -(r >> 1);
  drawFastHLine(x0 - r, y0, dy + 1, color);
  while (x < r) {
    if (p >= 0) {
      drawFastHLine(x0 - x, y0 + r, dx, color);
      drawFastHLine(x0 - x, y0 - r, dx, color);
      dy -= 2;
      p -= dy;
      r--;
    }
    dx += 2;
    p += dx;
    x++;
    drawFastHLine(x0 - r, y0 + x, dy + 1, color);
    drawFastHLine(x0 - r, y0 - x, dy + 1, color);
  }
}

void TFT_eSPI::fillCircleHelper(int32_t x0, int32_t y0, int32_t r, uint8_t corner, int32_t delta, uint32_t color) {
  int32_t f = 1 - r, ddF_x = 1, ddF_y = -r - r, y = 0;
  delta++;
  while (y < r) {
    if (f >= 0) {
      if (corner & 1) drawFastHLine(x0 - y, y0 + r, y + y + delta, color);
      if (corner & 2) drawFastHLine(x0 - y, y0 - r, y + y + delta, color);
      r--;
      ddF_y += 2;
      f += ddF_y;
    }
    y++;
    ddF_x += 2;
    f += ddF_x;
    if (corner & 1) drawFastHLine(x0 - r, y0 + y, r + r + delta, color);
    if (corner & 2) drawFastHLine(x0 - r, y0 - y, r + r + delta, color);
  }
}

void TFT_eSPI::drawRoundRect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint32_t color) {
  drawFastHLine(x + r, y, w - r - r, color);
  drawFastHLine(x + r, y + h - 1, w - r - r, color);
  drawFastVLine(x, y + r, h - r - r, color);
  drawFastVLine(x + w - 1, y + r, h - r - r, color);
  drawCircleHelper(x + r, y + r, r, 1, color);
  drawCircleHelper(x + w - r - 1, y + r, r, 2, color);
  drawCircleHelper(x + w - r - 1, y + h - r - 1, r, 4, color);
  drawCircleHelper(x + r, y + h - r - 1, r, 8, color);
}

void TFT_eSPI::fillRoundRect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint32_t color) {
  fillRect(x, y + r, w, h - r - r, color);
  fillCircleHelper(x + r, y + h - r - 1, r, 1, w - r - r - 1, color);
  fillCircleHelper(x + r, y + r, r, 2, w - r - r - 1, color);
}

void TFT_eSPI::fillTriangle(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t x2, int32_t y2, uint32_t color) {
  int32_t a, b, y, last;
  if (y0 > y1) transpose(y0, y1), transpose(x0, x1);
  if (y1 > y2) transpose(y2, y1), transpose(x2, x1);
  if (y0 > y1) transpose(y0, y1), transpose(x0, x1);
  if (y0 == y2) {
    a = b = x0;
    if (x1 < a) a = x1;
    else if (x1 > b) b = x1;
    if (x2 < a) a = x2;
    else if (x2 > b) b = x2;
    drawFastHLine(a, y0, b - a + 1, color);
    return;
  }
  const int32_t dx01 = x1 - x0, dy01 = y1 - y0, dx02 = x2 - x0, dy02 = y2 - y0, dx12 = x2 - x1, dy12 = y2 - y1;
  int32_t sa = 0, sb = 0;
  last = y1 == y2 ? y1 : y1 - 1;
  for (y = y0; y <= last; y++) {
    a = x0 + sa / dy01;
    b = x0 + sb / dy02;
    sa += dx01;
    sb += dx02;
    if (a > b) transpose(a, b);
    drawFastHLine(a, y, b - a + 1, color);
  }
  sa = dx12 * (y - y1);
  sb = dx02 * (y - y0);
  for (; y <= y2; y++) {
    a = x1 + sa / dy12;
    b = x0 + sb / dy02;
    sa += dx12;
    sb += dx02;
    if (a > b) transpose(a, b);
    drawFastHLine(a, y, b - a + 1, color);
  }
}

// ---- text (font 1) ----

uint16_t TFT_eSPI::decodeUTF8(uint8_t c) {
  if ((c & 0x80) == 0) {
    _decoderState = 0;
    return c;
  }
  if (_decoderState == 0) {
    if ((c & 0xE0) == 0xC0) {
      _decoderBuffer = (c & 0x1F) << 6;
      _decoderState = 1;
      return 0;
    }
    if ((c & 0xF0) == 0xE0) {
      _decoderBuffer = (c & 0x0F) << 12;
      _decoderState = 2;
      return 0;
    }
  } else if (_decoderState == 2) {
    _decoderBuffer |= (c & 0x3F) << 6;
    _decoderState--;
    return 0;
  } else {
    _decoderBuffer |= c & 0x3F;
    _decoderState = 0;
    return _decoderBuffer;
  }
  _decoderState = 0;
  return c;
}

uint16_t TFT_eSPI::decodeUTF8(const uint8_t *buf, uint16_t *index, uint16_t remaining) {
  uint16_t c = buf[(*index)++];
  if ((c & 0x80) == 0) return c;
  if ((c & 0xE0) == 0xC0 && remaining > 1) return ((c & 0x1F) << 6) | (buf[(*index)++] & 0x3F);
  if ((c & 0xF0) == 0xE0 && remaining > 2) {
    c = ((c & 0x0F) << 12) | ((buf[(*index)++] & 0x3F) << 6);
    return c | (buf[(*index)++] & 0x3F);
  }
  return c;
}

int16_t TFT_eSPI::textWidth(const char *s, uint8_t) const { return (int16_t)(strlen(s) * 6 * _textSize); }

void TFT_eSPI::drawChar(int32_t x, int32_t y, uint16_t c, uint32_t color, uint32_t bg, uint8_t size) {
  if (_vpOoB) return;
  const int32_t xd = x + _xDatum, yd = y + _yDatum;
  if (xd >= _vpW || yd >= _vpH || xd + 6 * size - 1 < _vpX || yd + 8 * size - 1 < _vpY) return;
  if (c > 255) return;
  if (c > 175) c++;  // TFT_eSPI's default: the classic GLCD font's off-by-one (cp437 off)
  const bool fillbg = bg != color;
  for (int i = 0; i < 6; i++) {
    uint8_t line = i == 5 ? 0 : deskFont[c * 5 + i];
    for (int j = 0; j < 8; j++, line >>= 1) {
      if (size == 1) {
        if (line & 1) drawPixel(x + i, y + j, color);
        else if (fillbg) drawPixel(x + i, y + j, bg);
      } else if (line & 1) {
        fillRect(x + i * size, y + j * size, size, size, color);
      } else if (fillbg) {
        fillRect(x + i * size, y + j * size, size, size, bg);
      }
    }
  }
}

int16_t TFT_eSPI::drawChar(uint16_t c, int32_t x, int32_t y, uint8_t) {
  if (!c) return 0;
  drawChar(x, y, c, _textColor, _textBg, _textSize);
  return 6 * _textSize;
}

int16_t TFT_eSPI::drawString(const char *s, int32_t x, int32_t y, uint8_t f) {
  const int16_t w = textWidth(s), h = 8 * _textSize;
  switch (_textDatum) {
    case TC_DATUM: x -= w / 2; break;
    case TR_DATUM: x -= w; break;
    case ML_DATUM: y -= h / 2; break;
    case MC_DATUM: x -= w / 2, y -= h / 2; break;
    case MR_DATUM: x -= w, y -= h / 2; break;
    case BL_DATUM: y -= h; break;
    case BC_DATUM: x -= w / 2, y -= h; break;
    case BR_DATUM: x -= w, y -= h; break;
    default: break;
  }
  const uint16_t len = (uint16_t)strlen(s);
  uint16_t n = 0;
  int16_t sum = 0;
  while (n < len) {
    const uint16_t c = decodeUTF8((const uint8_t *)s, &n, len - n);
    sum += drawChar(c, x + sum, y, f);
  }
  return sum;
}

int16_t TFT_eSPI::drawCentreString(const char *s, int32_t x, int32_t y, uint8_t f) {
  const uint8_t d = _textDatum;
  _textDatum = TC_DATUM;
  const int16_t w = drawString(s, x, y, f);
  _textDatum = d;
  return w;
}

size_t TFT_eSPI::write(uint8_t b) {
  if (_vpOoB) return 1;
  uint16_t c = decodeUTF8(b);
  if (!c || b == '\r') return 1;
  if (c == '\n') c += 22;
  const int16_t ch = 8 * _textSize;
  if (b == '\n') {
    _cy += ch;
    _cx = 0;
  } else {
    if (_wrapX && _cx + 6 * _textSize > width()) _cy += ch, _cx = 0;
    if (_wrapY && _cy >= height()) _cy = 0;
    _cx += drawChar(c, _cx, _cy, _textFont);
  }
  return 1;
}

size_t TFT_eSPI::print(const char *s) {
  size_t n = 0;
  while (*s) n += write((uint8_t)*s++);
  return n;
}
size_t TFT_eSPI::print(int v) { char b[16]; snprintf(b, sizeof b, "%d", v); return print(b); }
size_t TFT_eSPI::print(unsigned v) { char b[16]; snprintf(b, sizeof b, "%u", v); return print(b); }
size_t TFT_eSPI::print(long v) { char b[24]; snprintf(b, sizeof b, "%ld", v); return print(b); }
size_t TFT_eSPI::print(unsigned long v) { char b[24]; snprintf(b, sizeof b, "%lu", v); return print(b); }
size_t TFT_eSPI::print(double v, int places) { char b[48]; snprintf(b, sizeof b, "%.*f", places, v); return print(b); }

// ---- pushing pixels to the screen ----

void TFT_eSPI::setAddrWindow(int32_t x, int32_t y, int32_t w, int32_t h) {
  _winX = x, _winY = y, _winW = w, _winH = h, _winPos = 0;
}

void TFT_eSPI::pushPixels(const void *data, uint32_t len) {
  const uint16_t *d = (const uint16_t *)data;
  for (uint32_t i = 0; i < len; i++, _winPos++) {
    if (_winW <= 0 || _winPos >= _winW * _winH) return;
    const int32_t x = _winX + _winPos % _winW, y = _winY + _winPos / _winW;
    if (x >= 0 && y >= 0 && x < _w && y < _h) put(x, y, _swapBytes ? d[i] : swap16(d[i]));
  }
}

void TFT_eSPI::readRect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t *data) {
  for (int32_t r = 0; r < h; r++)
    for (int32_t c = 0; c < w; c++) {
      const int32_t X = x + c, Y = y + r;
      const uint16_t v = X >= 0 && Y >= 0 && X < _w && Y < _h ? _buf[Y * _w + X] : 0;
      *data++ = _swapBytes ? v : swap16(v);
    }
}

void *TFT_eSprite::createSprite(int16_t w, int16_t h, uint8_t) {
  deleteSprite();
  _buf = (uint16_t *)calloc((size_t)w * h, sizeof(uint16_t));
  if (!_buf) return nullptr;
  _w = w, _h = h;
  resetViewport();
  return _buf;
}

void TFT_eSprite::deleteSprite() {
  free(_buf);
  _buf = nullptr;
  _w = _h = 0;
  resetViewport();
}

void TFT_eSprite::pushSprite(int32_t x, int32_t y) { pushSprite(x, y, 0, 0, _w, _h); }

void TFT_eSprite::pushSprite(int32_t tx, int32_t ty, int32_t sx, int32_t sy, int32_t sw, int32_t sh) {
  if (!_buf || !_tft || !_tft->screen()) return;
  const int32_t W = _tft->width(), H = _tft->height();
  for (int32_t r = 0; r < sh; r++)
    for (int32_t c = 0; c < sw; c++) {
      const int32_t X = tx + c, Y = ty + r, SX = sx + c, SY = sy + r;
      if (X < 0 || Y < 0 || X >= W || Y >= H || SX < 0 || SY < 0 || SX >= _w || SY >= _h) continue;
      _tft->screen()[Y * W + X] = swap16(_buf[SY * _w + SX]);
    }
}
