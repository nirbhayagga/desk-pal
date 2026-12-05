// Hardware check for the CYD. What to look for:
//  - Five bars labelled RED, GREEN, BLUE, WHITE, BLACK. If a bar's color doesn't
//    match its label, the display needs a different driver or color order.
//  - Touching the screen draws a dot where you touched and prints the raw values.
//  - The RGB LED on the back cycles red, green, blue.
//  - "light" is the sensor next to the screen: cover it and the number changes.
#include <Arduino.h>
#include <SPI.h>
#include <TFT_eSPI.h>
#include <XPT2046_Touchscreen.h>

static const int TOUCH_CS = 33, TOUCH_IRQ = 36, TOUCH_CLK = 25, TOUCH_MISO = 39, TOUCH_MOSI = 32;
#ifndef BOARD_E32  // the ESP32-32E display: PLATFORMIO_BUILD_FLAGS=-DBOARD_E32=1 pio run -e hwtest -t upload
#define BOARD_E32 0
#endif
static const int LED_R = BOARD_E32 ? 22 : 4, LED_G = 16, LED_B = 17, LDR = 34;  // on the ESP32-32E, 34 is the battery

TFT_eSPI tft;
SPIClass touchSpi(VSPI);
XPT2046_Touchscreen ts(TOUCH_CS, TOUCH_IRQ);

static void led(bool r, bool g, bool b) {  // the LED is active low
  digitalWrite(LED_R, !r);
  digitalWrite(LED_G, !g);
  digitalWrite(LED_B, !b);
}

static void drawBars() {
  struct { uint16_t color; const char *name; uint16_t ink; } bars[] = {
    {TFT_RED, "RED", TFT_WHITE}, {TFT_GREEN, "GREEN", TFT_BLACK}, {TFT_BLUE, "BLUE", TFT_WHITE},
    {TFT_WHITE, "WHITE", TFT_BLACK}, {TFT_BLACK, "BLACK", TFT_WHITE},
  };
  const int w = tft.width() / 5;
  for (int i = 0; i < 5; i++) {
    tft.fillRect(i * w, 0, w, 150, bars[i].color);
    tft.setTextColor(bars[i].ink, bars[i].color);
    tft.drawCentreString(bars[i].name, i * w + w / 2, 65, 2);
  }
  tft.fillRect(0, 150, tft.width(), tft.height() - 150, TFT_NAVY);
  tft.setTextColor(TFT_YELLOW, TFT_NAVY);
  tft.drawString("CYD hardware test - touch the screen", 6, 156, 2);
}

void setup() {
  Serial.begin(115200);
  pinMode(LED_R, OUTPUT);
  pinMode(LED_G, OUTPUT);
  pinMode(LED_B, OUTPUT);
  led(false, false, false);
  if (BOARD_E32) {  // GPIO 4 is its speaker amplifier, on while low
    pinMode(4, OUTPUT);
    digitalWrite(4, HIGH);
  }

  tft.init();
  tft.setRotation(1);  // landscape, USB port on the right
  drawBars();

  touchSpi.begin(TOUCH_CLK, TOUCH_MISO, TOUCH_MOSI, TOUCH_CS);
  ts.begin(touchSpi);
  ts.setRotation(1);

  Serial.printf("hwtest up: %dx%d, free heap %lu\n", tft.width(), tft.height(), (unsigned long)ESP.getFreeHeap());
}

void loop() {
  static uint32_t lastLed = 0, lastInfo = 0;
  static int step = 0;
  const uint32_t now = millis();

  if (now - lastLed > 700) {
    lastLed = now;
    step = (step + 1) % 3;
    led(step == 0, step == 1, step == 2);
  }

  if (ts.touched()) {
    TS_Point p = ts.getPoint();
    // Rough raw-to-pixel mapping; it gets calibrated properly later.
    const int x = constrain(map(p.x, 200, 3700, 0, tft.width()), 0, tft.width() - 1);
    const int y = constrain(map(p.y, 240, 3800, 0, tft.height()), 0, tft.height() - 1);
    tft.fillCircle(x, y, 3, TFT_MAGENTA);
    char buf[48];
    snprintf(buf, sizeof buf, "touch raw x=%4d y=%4d z=%4d   ", p.x, p.y, p.z);
    tft.setTextColor(TFT_WHITE, TFT_NAVY);
    tft.drawString(buf, 6, 180, 2);
    Serial.println(buf);
  }

  if (now - lastInfo > 1000) {
    lastInfo = now;
    char buf[48];
    snprintf(buf, sizeof buf, "%s %4d   up %lus   ", BOARD_E32 ? "battery" : "light", analogRead(LDR), (unsigned long)(now / 1000));
    tft.setTextColor(TFT_WHITE, TFT_NAVY);
    tft.drawString(buf, 6, 204, 2);
    Serial.println(buf);
  }
  delay(10);
}
