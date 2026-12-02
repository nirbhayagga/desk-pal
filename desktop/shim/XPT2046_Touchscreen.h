// The touch controller, for the desktop build: the mouse (or a finger on a touch screen).
#pragma once
#include <stdint.h>
#include "SPI.h"

class TS_Point {
 public:
  TS_Point() {}
  TS_Point(int16_t x, int16_t y, int16_t z) : x(x), y(y), z(z) {}
  int16_t x = 0, y = 0, z = 0;
};

class XPT2046_Touchscreen {
 public:
  XPT2046_Touchscreen(uint8_t cs, uint8_t irq = 255) {}
  bool begin(SPIClass &) { return true; }
  bool begin() { return true; }
  void setRotation(uint8_t) {}
  bool touched();
  TS_Point getPoint();
};
