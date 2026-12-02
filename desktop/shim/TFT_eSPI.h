// TFT_eSPI, the display library, for the desktop build: the screen is a 320x240 RGB565 buffer
// the desktop app shows, and sprites are buffers like on the board. The shapes, the built-in
// 5x7 font (font 1) and its quirks (UTF-8 decoding, the "cp437" off-by-one above 175, wrapping)
// follow TFT_eSPI 2.5, so the screen comes out the same pixel for pixel.
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include "Arduino.h"

#define TFT_BLACK 0x0000
#define TFT_NAVY 0x000F
#define TFT_BLUE 0x001F
#define TFT_GREEN 0x07E0
#define TFT_RED 0xF800
#define TFT_MAGENTA 0xF81F
#define TFT_YELLOW 0xFFE0
#define TFT_WHITE 0xFFFF
#define TL_DATUM 0
#define TC_DATUM 1
#define TR_DATUM 2
#define ML_DATUM 3
#define MC_DATUM 4
#define MR_DATUM 5
#define BL_DATUM 6
#define BC_DATUM 7
#define BR_DATUM 8

class TFT_eSPI {
 public:
  TFT_eSPI(int16_t w = 240, int16_t h = 320);
  virtual ~TFT_eSPI() {}
  void init() {}
  void begin() {}
  void setRotation(uint8_t r);
  int16_t width() const { return _vpDatum ? _vpW - _vpX : _w; }
  int16_t height() const { return _vpDatum ? _vpH - _vpY : _h; }

  void setSwapBytes(bool s) { _swapBytes = s; }
  bool getSwapBytes() const { return _swapBytes; }
  void startWrite() {}
  void endWrite() {}
  void setAddrWindow(int32_t x, int32_t y, int32_t w, int32_t h);
  void pushPixels(const void *data, uint32_t len);
  void readRect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t *data);
  void setViewport(int32_t x, int32_t y, int32_t w, int32_t h, bool vpDatum = true);
  void resetViewport();

  void drawPixel(int32_t x, int32_t y, uint32_t color);
  void drawFastHLine(int32_t x, int32_t y, int32_t w, uint32_t color);
  void drawFastVLine(int32_t x, int32_t y, int32_t h, uint32_t color);
  void fillRect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color);
  void fillScreen(uint32_t color) { fillRect(0, 0, _w, _h, color); }
  void drawRect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color);
  void drawLine(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t color);
  void drawCircle(int32_t x0, int32_t y0, int32_t r, uint32_t color);
  void drawCircleHelper(int32_t x0, int32_t y0, int32_t r, uint8_t corner, uint32_t color);
  void fillCircle(int32_t x0, int32_t y0, int32_t r, uint32_t color);
  void fillCircleHelper(int32_t x0, int32_t y0, int32_t r, uint8_t corner, int32_t delta, uint32_t color);
  void drawRoundRect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint32_t color);
  void fillRoundRect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint32_t color);
  void fillTriangle(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t x2, int32_t y2, uint32_t color);
  uint16_t color565(uint8_t r, uint8_t g, uint8_t b) { return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3); }

  void setTextSize(uint8_t s) { _textSize = s ? s : 1; }
  void setTextFont(uint8_t f) { _textFont = f; }
  void setTextColor(uint16_t c) { _textColor = _textBg = c; }
  void setTextColor(uint16_t c, uint16_t bg, bool = false) { _textColor = c, _textBg = bg; }
  void setTextDatum(uint8_t d) { _textDatum = d; }
  void setTextWrap(bool x, bool y = false) { _wrapX = x, _wrapY = y; }
  void setCursor(int16_t x, int16_t y) { _cx = x, _cy = y; }
  int16_t getCursorX() const { return _cx; }
  int16_t getCursorY() const { return _cy; }
  int16_t textWidth(const char *s, uint8_t font = 1) const;
  int16_t textWidth(const String &s) const { return textWidth(s.c_str()); }
  int16_t fontHeight(int16_t = 1) const { return 8 * _textSize; }
  void drawChar(int32_t x, int32_t y, uint16_t c, uint32_t color, uint32_t bg, uint8_t size);
  int16_t drawChar(uint16_t c, int32_t x, int32_t y, uint8_t font = 1);
  int16_t drawString(const char *s, int32_t x, int32_t y, uint8_t font = 1);
  int16_t drawString(const String &s, int32_t x, int32_t y, uint8_t font = 1) { return drawString(s.c_str(), x, y, font); }
  int16_t drawCentreString(const char *s, int32_t x, int32_t y, uint8_t font = 1);
  size_t write(uint8_t c);
  size_t print(const char *s);
  size_t print(const String &s) { return print(s.c_str()); }
  size_t print(char c) { return write((uint8_t)c); }
  size_t print(int v);
  size_t print(unsigned v);
  size_t print(long v);
  size_t print(unsigned long v);
  size_t print(double v, int places = 2);
  size_t println(const char *s = "") { return print(s) + write('\n'); }

  uint16_t *screen() { return _buf; }  // the desktop app reads this (RGB565, not swapped)

 protected:
  virtual void put(int32_t x, int32_t y, uint16_t color);   // no clipping
  virtual void span(int32_t x, int32_t y, int32_t w, uint16_t color);
  uint16_t decodeUTF8(uint8_t c);
  uint16_t decodeUTF8(const uint8_t *buf, uint16_t *index, uint16_t remaining);

  int16_t _w, _h;
  uint16_t *_buf = nullptr;
  bool _swapBytes = false;
  int32_t _vpX = 0, _vpY = 0, _vpW, _vpH, _xDatum = 0, _yDatum = 0;
  bool _vpDatum = false, _vpOoB = false;
  int32_t _winX = 0, _winY = 0, _winW = 0, _winH = 0, _winPos = 0;
  int16_t _cx = 0, _cy = 0;
  uint8_t _textSize = 1, _textFont = 1, _textDatum = TL_DATUM;
  uint16_t _textColor = 0xFFFF, _textBg = 0xFFFF;
  bool _wrapX = true, _wrapY = false;
  uint8_t _decoderState = 0;
  uint16_t _decoderBuffer = 0;
};

// A sprite: an off-screen buffer. Its 16-bit pixels are stored byte-swapped, as TFT_eSPI does,
// since the firmware writes some of them straight into the buffer (getPointer).
class TFT_eSprite : public TFT_eSPI {
 public:
  explicit TFT_eSprite(TFT_eSPI *tft) : TFT_eSPI(0, 0), _tft(tft) {}
  ~TFT_eSprite() override { deleteSprite(); }
  void *createSprite(int16_t w, int16_t h, uint8_t frames = 1);
  void deleteSprite();
  bool created() const { return _buf != nullptr; }
  void setColorDepth(int8_t) {}
  void *getPointer() { return _buf; }
  void pushSprite(int32_t x, int32_t y);
  void pushSprite(int32_t tx, int32_t ty, int32_t sx, int32_t sy, int32_t sw, int32_t sh);

 protected:
  void put(int32_t x, int32_t y, uint16_t color) override;
  void span(int32_t x, int32_t y, int32_t w, uint16_t color) override;

 private:
  TFT_eSPI *_tft;
};
