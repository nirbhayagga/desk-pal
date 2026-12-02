#pragma once
#include <stdint.h>
#define VSPI 3
#define HSPI 2
class SPIClass {
 public:
  explicit SPIClass(int bus = VSPI) {}
  void begin(int sck = -1, int miso = -1, int mosi = -1, int ss = -1) {}
};
