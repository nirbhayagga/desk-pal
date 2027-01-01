// CYD gift: a desk clock with the date, the weather and forecast, the days-together count,
// and a pixel pet in front of the Las Vegas skyline (or in its living room or bedroom). The
// sky follows the time of day and the weather; holidays and your own special days bring
// costumes, decorations, friends and letters. It never needs Wi-Fi to run: the clock can be
// set by hand, and saved networks are tried in the background.
#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <SPI.h>
#include <TFT_eSPI.h>
#include <XPT2046_Touchscreen.h>
#include <time.h>
#include <sys/time.h>
#include <esp_sntp.h>
#include <Preferences.h>
#include "defaults.h"
#include "app.h"
#include "art.h"
#include "draw.h"
#include "friends.h"
#include "house.h"
#include "letters.h"
#include "mate.h"
#include "messages.h"
#include "netbg.h"
#include "text.h"
#include "net.h"
#include "pages.h"
#include "food.h"
#include "ota.h"
#include "reminders.h"
#include "pack.h"
#include "pet.h"
#include "portal.h"
#include "scene.h"
#include "settings.h"
#include "sound.h"
#include "skins.h"
#include "talk.h"
#include "theme.h"


static const int TOUCH_CS = 33, TOUCH_IRQ = 36, TOUCH_CLK = 25, TOUCH_MISO = 39, TOUCH_MOSI = 32;
static const int LED_R = BOARD_E32 ? 22 : 4, LED_G = 16, LED_B = 17, BOOT_BTN = 0, BACKLIGHT = 21, LIGHT_PIN = 34;

// Raw touch readings at the screen edges. These defaults are rough; the touch setup
// screen measures the real ones and saves them.
struct TouchCal {
  int xMin = 200, xMax = 3700, yMin = 240, yMax = 3800;
} cal;
static bool calSaved = false;
static bool flipped = false;  // the picture is upside down now (cfg.flip); the calibration is for right way up
static const int TOUCH_MIN_Z = 400;  // lighter presses than this are noise

// Screen layout (landscape, 320x240). Rows above BAND_Y are redrawn only when something
// changes; the band below is the pet's and redraws about 25 times a second.
static const int TOP_H = 30, CLOCK_Y = 40, COUNTER_Y = 106, LINE2_Y = 126;
static const int MENU_X = 152;                // the menu button in the top bar
static const int FOOD_X = 262, FOOD_Y = 206;  // tap area around the bowl and the can
static const uint16_t C_ALERT = rgb(255, 164, 84);

TFT_eSPI tft;
TFT_eSprite canvas(&tft);
SPIClass touchSpi(VSPI);
XPT2046_Touchscreen ts(TOUCH_CS, TOUCH_IRQ);

Weather weather;
static bool weatherHeld = false;  // a test value set over the serial port

Theme theme;
bool topDirty = true, screenOff = false;
const char *const DAY_NAMES[7] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
const char *const MONTH_NAMES[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

static int lastMin = -1, lastTick = -1, lastSec = -1, shotStage = 0, animLeft = 0, pendingLetter = -1;
constexpr int PENDING_MSG = 10000;  // pendingLetter: the pet is bringing a message (messages.h), not a letter
static char heartFrom[26] = "";     // a heart came (a message that was only hearts): line 2 says who from
static uint32_t heartUntil = 0;
static bool heartWaiting = false;   // it came at night: the pet shows it in the morning
static uint32_t animNow = 0, animStep = 40, nextWeather = 0, brightUntil = 0;
static bool bandFull = true;  // the band area was drawn over: send the next band frame whole (pushBand)
static char line2[48] = "";
static uint16_t line2Color = C_TEXT;
static Room room = ROOM_OUTSIDE;
static bool roomSet = false, clockOnly = false, dark = false;
static int roomTest = -1;  // serial "room N": a room for testing, never saved
static int roomNext = -1;  // the room the pet is walking out to
static uint32_t roomLeftAt = 0;
static bool otaWanted = false;  // the phone page asked for an update check
static reminders::Reminder remNow;  // a reminder showing: line 2 and the pet's bubble, until she taps
static bool remOn = false;
static uint32_t remUntil = 0, remNextSay = 0;
static reminders::Reminder alarmRem;  // an alarm: rings until a touch, and again after a snooze
static bool alarmOn = false, alarmTouch = false;
static uint32_t alarmFrom = 0, alarmRing = 0, alarmAgain = 0, snoozedAt = 0;  // alarmAgain: snoozing until then (0: not)
static const uint32_t SNOOZE_MS = 9 * 60000UL;
static tm snoozeTo;  // the time it rings again, to show
static int stoppedMin = -1;  // the other board stopped the alarm for this minute before it rang here
static uint32_t stoppedAt = 0;
static bool stoppedSnooze = false;
static char note[48] = "";   // appNote
static uint32_t noteUntil = 0;
static uint32_t touchedAt = 0;
static int roomHeld = -1;  // a room she sent it to (a double-tap at the edge), until roomHeldUntil or bedtime
static uint32_t roomHeldUntil = 0;

// Where the rooms are, left to right: the pet walks out the side toward the next one.
static int roomOrder(Room r) {
  static const uint8_t ORDER[ROOM_COUNT] = {0, 1, 5, 2, 4, 3};  // outside, living, dining, kitchen, game, bedroom
  return ORDER[r];
}
static float lightF = -1;
static int lightRaw = 0;

static void ledOff() {  // the LED is active low
  digitalWrite(LED_R, HIGH);
  digitalWrite(LED_G, HIGH);
  digitalWrite(LED_B, HIGH);
}

#ifndef DESKTOP
// The light on the back, as a soft glow on the wall behind the board: it breathes slowly, and a
// holiday's colors fade from one to the next.
static void glowBegin() {
  const int pins[] = {LED_R, LED_G, LED_B};
  for (int i = 0; i < 3; i++) {  // channels of their own: the backlight's timer runs at 8 bits
    ledcAttachChannel(pins[i], 5000, 12, 2 + i);
    ledcWrite(pins[i], 4095);  // active low: off
  }
}

static void glow(bool on, uint32_t now) {
  static uint32_t last = 0;
  static bool lit = false;
  if (now - last < 30 || (!on && !lit)) return;
  last = now;
  lit = on;
  float c[3] = {0, 0, 0};  // as on the screen, 0-255
  uint8_t a[3], b[3];
  const int fade = 10000, k = now / fade % 3;
  if (alarmOn) {
    c[0] = 255, c[1] = 200, c[2] = 120;
  } else if (cfg.glowHol && sceneRimColor(theme.rim, k, a) && sceneRimColor(theme.rim, k + 1, b)) {
    const float f = now % fade / (float)fade;
    for (int i = 0; i < 3; i++) c[i] = a[i] + (b[i] - a[i]) * f;
  } else if (cfg.glow == GL_RAINBOW) {
    const float h = now % 60000 / 10000.0f;  // a turn a minute
    for (int i = 0; i < 3; i++) c[i] = 255 * constrain(fabsf(fmodf(h + (i ? 6 - 2 * i : 0), 6) - 3) - 1, 0.0f, 1.0f);
  } else {
    static const uint8_t PINK[] = {255, 110, 160}, WARM[] = {255, 170, 80}, BLUE[] = {70, 130, 255}, PURPLE[] = {170, 80, 255};
    const uint8_t *s = cfg.glow == GL_WARM ? WARM : cfg.glow == GL_BLUE ? BLUE : cfg.glow == GL_PURPLE ? PURPLE : PINK;
    for (int i = 0; i < 3; i++) c[i] = s[i];
  }
  const float breath = on ? 0.7f - 0.3f * cosf(now % (alarmOn ? 1000 : 8000) * (2 * PI / (alarmOn ? 1000 : 8000))) : 0;
  static const float BALANCE[] = {1, 0.5f, 0.7f};  // the green and blue ones look brighter than the red
  const int pins[] = {LED_R, LED_G, LED_B};
  for (int i = 0; i < 3; i++) ledcWrite(pins[i], 4095 - (int)(4095 * breath * BALANCE[i] * powf(c[i] / 255, 2.2f)));
}
#endif

static void setBacklight(uint8_t level) {
  static int current = -1;
  if (level == current) return;
  current = level;
  ledcWrite(BACKLIGHT, level);
}

static void centerText(const char *s, int y, int size, uint16_t color) {
  tft.setTextSize(size);
  tft.setTextColor(color, C_BG);
  tft.setCursor((tft.width() - tft.textWidth(s)) / 2, y);
  tft.print(s);
}

// ---- The clock ----

bool clockKnown() { return time(nullptr) > 1700000000; }

static void saveClock() {
  if (!clockKnown()) return;
  Preferences p;
  p.begin("cfg", false);
  p.putLong64("last", (int64_t)time(nullptr));
  p.end();
}

time_t clockLastSaved() {
  Preferences p;
  p.begin("cfg", true);
  const time_t t = (time_t)p.getLong64("last", 0);
  p.end();
  return t;
}

void clockSetEpoch(time_t t) {
  timeval tv = {};  // tv_sec is a 32-bit long on Windows: set, not brace-initialized
  tv.tv_sec = t;
  settimeofday(&tv, nullptr);
  saveClock();
  lastMin = -1;
  topDirty = true;
}

// The skyline for the settings: a city by name, or the nearest one in the pack to the weather's
// place (within 250 km; Las Vegas otherwise). -1 is Las Vegas, built in.
static int pickCity() {
  if (!strcasecmp(cfg.city, "Las Vegas")) return -1;
  for (int i = 0; i < assets::cities(); i++)
    if (cfg.city[0] && !strcasecmp(cfg.city, assets::city(i).name)) return i;
  if (!cfg.lat[0] || !cfg.lon[0]) return -1;
  const float lat = atof(cfg.lat), lon = atof(cfg.lon);
  auto km = [&](float la, float lo) {
    const float dx = (lo - lon) * cosf((la + lat) * 0.5f * PI / 180) * 111.2f, dy = (la - lat) * 111.2f;
    return sqrtf(dx * dx + dy * dy);
  };
  int best = -1;
  float bestKm = km(36.17f, -115.14f);
  for (int i = 0; i < assets::cities(); i++) {
    const float d = km(assets::city(i).lat / 100.0f, assets::city(i).lon / 100.0f);
    if (d < bestKm) bestKm = d, best = i;
  }
  return bestKm < 250 ? best : -1;
}

static void applyCity() {
  const int c = pickCity();
  if (c != sceneCity()) {
    sceneSetCity(c);
    topDirty = true;
  }
}

void appSettingsChanged(bool place) {
  applyCity();
  lastMin = -1;  // the theme, the room, the sky, line 2
  if (place) {
    weather = Weather();
    nextWeather = millis();
  }
  topDirty = true;
}

void clockSetLocal(const tm &t) {
  tm c = t;
  c.tm_sec = 0;
  c.tm_isdst = -1;
  timeval tv = {};  // tv_sec is a 32-bit long on Windows: set, not brace-initialized
  tv.tv_sec = mktime(&c);
  settimeofday(&tv, nullptr);
  saveClock();
  lastMin = -1;
  topDirty = true;
}

// ---- Touch ----

// Averages a few raw samples; false if the press is too light to trust.
static bool readRaw(int &rx, int &ry) {
  if (!ts.touched()) return false;
  long sx = 0, sy = 0;
  for (int i = 0; i < 4; i++) {
    const TS_Point p = ts.getPoint();
    if (p.z < TOUCH_MIN_Z) return false;
    sx += p.x;
    sy += p.y;
  }
  rx = sx / 4;
  ry = sy / 4;
  return true;
}

// Touch position in screen pixels, smoothed while the finger stays down.
static bool readTouch(int &x, int &y) {
  static float fx = -1, fy = -1;
  int rx, ry;
  if (!readRaw(rx, ry)) {
    fx = fy = -1;
    return false;
  }
  float nx = constrain(map(rx, cal.xMin, cal.xMax, 0, tft.width()), 0, tft.width() - 1);
  float ny = constrain(map(ry, cal.yMin, cal.yMax, 0, tft.height()), 0, tft.height() - 1);
  if (flipped) {
    nx = tft.width() - 1 - nx;
    ny = tft.height() - 1 - ny;
  }
  if (fx < 0) {
    fx = nx;
    fy = ny;
  } else {
    fx += (nx - fx) * 0.4f;
    fy += (ny - fy) * 0.4f;
  }
  x = (int)fx;
  y = (int)fy;
  return true;
}

static void loadCal() {
  Preferences p;
  p.begin("touch", true);
  calSaved = p.isKey("xMin");
  if (calSaved) {
    cal.xMin = p.getInt("xMin");
    cal.xMax = p.getInt("xMax");
    cal.yMin = p.getInt("yMin");
    cal.yMax = p.getInt("yMax");
  }
  p.end();
}

// Touch setup: tap four targets, and it works out where the screen edges are in raw touch units.
// First start, or hold the BOOT button for 3 seconds and let go. It runs a step at a time from
// loop(), so the serial port, Wi-Fi and the phone page keep working while it waits for a finger.
static struct {
  int8_t step = -1;  // the target being tapped; -1 when it isn't running
  uint8_t phase;     // 0 lift the finger, 1 press, 2 settle, 3 sample, 4 lift, 5 "All set!"
  uint32_t at;       // when this phase started (or the last sample)
  int n;
  long sx, sy, rx[4], ry[4];
} tsu;
static const int TSU_M = 24;  // the targets' distance from the edges

static void touchSetupDraw() {
  const int W = tft.width(), H = tft.height();
  const int x = tsu.step == 0 || tsu.step == 3 ? TSU_M : W - TSU_M, y = tsu.step < 2 ? TSU_M : H - TSU_M;
  tft.fillScreen(C_BG);
  centerText("Touch setup", 80, 2, C_PINK);
  centerText("Tap the center of the target", 110, 2, C_TEXT);
  centerText("and hold it for a moment", 130, 2, C_TEXT);
  tft.drawCircle(x, y, 10, C_YELLOW);
  tft.drawFastHLine(x - 16, y, 33, C_YELLOW);
  tft.drawFastVLine(x, y - 16, 33, C_YELLOW);
}

static void touchSetupStart() {
  tsu.step = 0;
  tsu.phase = 0;
  screenOff = false;
  setBacklight(255);
  touchSetupDraw();
  Serial.println("touch: setup started");
}

// One step of the touch setup; false when it isn't running.
static bool touchSetupLoop(uint32_t now) {
  if (tsu.step < 0) return false;
  const int W = tft.width(), H = tft.height();
  int x, y;
  switch (tsu.phase) {
    case 0:  // a finger still down from before doesn't count
      if (!ts.touched()) tsu.phase = 1;
      break;
    case 1:
      if (readRaw(x, y)) {
        tsu.phase = 2;
        tsu.at = now;
      }
      break;
    case 2:  // let the press settle
      if (now - tsu.at >= 150) {
        tsu.phase = 3;
        tsu.n = 0;
        tsu.sx = tsu.sy = 0;
      }
      break;
    case 3:  // 20 samples, 10 ms apart
      if (now - tsu.at < 10 || !readRaw(x, y)) break;
      tsu.at = now;
      tsu.sx += x;
      tsu.sy += y;
      if (++tsu.n == 20) {
        const int corner = flipped ? (tsu.step + 2) % 4 : tsu.step;  // upside down, it's the opposite corner
        tsu.rx[corner] = tsu.sx / 20;
        tsu.ry[corner] = tsu.sy / 20;
        tft.fillCircle(tsu.step == 0 || tsu.step == 3 ? TSU_M : W - TSU_M, tsu.step < 2 ? TSU_M : H - TSU_M, 6, C_GRASS);
        tsu.phase = 4;
        tsu.at = 0;
      }
      break;
    case 4:  // lifted, then a moment before the next target
      if (!tsu.at) {
        if (!ts.touched()) tsu.at = now | 1;
      } else if (now - tsu.at >= 250) {
        if (++tsu.step < 4) {
          tsu.phase = 0;
          touchSetupDraw();
          break;
        }
        // Raw value per pixel along each axis, then out to the screen edges.
        const long *rx = tsu.rx, *ry = tsu.ry;
        const float left = (rx[0] + rx[3]) / 2.0f, right = (rx[1] + rx[2]) / 2.0f;
        const float top = (ry[0] + ry[1]) / 2.0f, bottom = (ry[2] + ry[3]) / 2.0f;
        const float sx = (right - left) / (W - 2 * TSU_M), sy = (bottom - top) / (H - 2 * TSU_M);
        cal.xMin = lroundf(left - TSU_M * sx);
        cal.xMax = lroundf(right + TSU_M * sx);
        cal.yMin = lroundf(top - TSU_M * sy);
        cal.yMax = lroundf(bottom + TSU_M * sy);
        Preferences p;
        p.begin("touch", false);
        p.putInt("xMin", cal.xMin);
        p.putInt("xMax", cal.xMax);
        p.putInt("yMin", cal.yMin);
        p.putInt("yMax", cal.yMax);
        p.end();
        calSaved = true;
        Serial.printf("touch: x %d..%d, y %d..%d\n", cal.xMin, cal.xMax, cal.yMin, cal.yMax);
        tft.fillScreen(C_BG);
        centerText("All set!", 110, 2, C_PINK);
        tsu.phase = 5;
        tsu.at = now;
      }
      break;
    case 5:
      if (now - tsu.at >= 1000) {
        tsu.step = -1;
        tft.fillScreen(C_BG);
        bandFull = true;
        topDirty = true;
        lastMin = -1;
        if (page != PG_NONE) pageOpen(page, now);  // the phone page, say, under it: drawn again
      }
      break;
  }
  return true;
}

#ifndef DESKTOP  // a window is never upside down
// Turns the picture (and, in readTouch, the touches) to match the setting.
static void applyFlip() {
  flipped = cfg.flip;
  tft.setRotation(flipped ? 3 : 1);
  tft.fillScreen(C_BG);
  bandFull = true;
  lastMin = -1;
  pageRedraw();
  if (tsu.step >= 0) touchSetupStart();  // its targets moved: from the first one again
}
#endif

// ---- Updates ----

// The band buffer, made again after it was lent out for an HTTPS request (netbg.h, runOta). If the
// memory has been split up meanwhile, a restart puts it back together.
static void screenBufferBack() {
  if (!canvas.created() && !canvas.createSprite(SCREEN_W, BAND_H)) {
    Serial.println("no memory for the screen buffer after a download: restarting");
    delay(200);
    ESP.restart();
  }
  bandFull = true;
  topDirty = true;
}

// While an update downloads the screen shows only this (the art pack may be getting rewritten).
static void otaProgress(const char *what, int pct) {
  static const char *shown = nullptr;
  if (what != shown) {
    shown = what;
    setBacklight(255);
    tft.fillScreen(C_BG);
    bandFull = true;
    centerText("Updating...", 90, 2, C_PINK);
    centerText(strcmp(what, "app") ? "New art" : "New version", 118, 2, C_TEXT);
    centerText("Leave me plugged in!", 196, 1, C_DIM);
    tft.drawRect(59, 149, 202, 14, C_TEXT);
  }
  tft.fillRect(61, 151, 198 * pct / 100, 10, C_PINK);
}

static void runOta(bool install) {
  char msg[96];
#ifdef DESKTOP  // the app only asks whether a new version is out, on a thread of its own (desktop/net_desk.cpp)
  ota::check(false, msg, sizeof msg, nullptr);
  return;
#endif
  netbg::pause(true);  // the download wants the memory a second connection would take
  for (int i = 0; i < 200 && !netbg::idle(); i++) delay(50);
  canvas.deleteSprite();  // and HTTPS wants the band buffer's memory too (netbg.h)
  const bool ok = ota::check(install, msg, sizeof msg, otaProgress);
  screenBufferBack();
  if (install && !ok) {  // it may have drawn its progress screen: back to the clock
    tft.fillScreen(C_BG);
    bandFull = true;
    topDirty = true;
    lastMin = -1;
  }
  netbg::pause(false);
}

// ---- Messages (ntfy, on the network task) ----

static bool onlyHearts(const char *s) {  // "<3", "<3 <3", or emoji only (which the screen drops)
  for (; *s; s++) {
    if (*s == ' ') continue;
    if (s[0] == '<' && s[1] == '3') {
      s++;
      continue;
    }
    return false;
  }
  return true;
}

static void showHeart(uint32_t now) {
  heartWaiting = false;
  heartUntil = now + 10 * 60000UL;
  screenOff = false;
  brightUntil = now + 60000;
  petAct(ACT_LOVE, now);
  sound::play(sound::HEART);
  petSay(heartFrom[0] ? "<3 <3 <3" : "<3", now, 5000);
  topDirty = true;
}

static void gotMessage(const netbg::Incoming &in, uint32_t now, bool night) {
  char title[sizeof messages::Msg::title], text[sizeof messages::Msg::text];
  toScreen(in.title, title, sizeof title);
  toScreen(in.text, text, sizeof text);
  if (onlyHearts(text)) {
    snprintf(heartFrom, sizeof heartFrom, "%s", title);
    if (night) heartWaiting = true;
    else showHeart(now);
    return;
  }
  messages::add(in.time > 1600000000 ? in.time : (uint32_t)time(nullptr), title, text);  // the server's time, or now
  topDirty = true;
  if (pendingLetter >= 0) {
    pendingLetter = PENDING_MSG;  // already carrying a letter: the message comes first, the letter after
  } else if (!night && page != PG_LETTER && !petAway()) {  // next door: it's brought once the pal is back
    pendingLetter = PENDING_MSG;
    petDeliver(now);
  }
}

bool appHeartsOn() { return cfg.ntfyOn && cfg.ntfyServer[0] && cfg.ntfyReply[0]; }

bool appSendNote(const char *text) {  // "" is a heart
  static uint32_t last = 0;
  const uint32_t now = millis();
  if (last && now - last < 10000) {  // one at a time
    if (text[0]) petSay("One sec, the last one is going.", now, 3000);
    return false;
  }
  last = now;
  char from[40];
  toUtf8(cfg.owner, from, sizeof from);
  netbg::sendNote(from, text);
  petAct(ACT_LOVE, now);
  sound::play(sound::SENT);
  return true;
}

void appSendHeart() { appSendNote(""); }

void appCheckUpdate() { otaWanted = true; }

// ---- Wi-Fi ----

static void resetWifiAndRestart() {
  setBacklight(255);
  tft.fillScreen(C_BG);
  bandFull = true;
  centerText("Forgetting Wi-Fi...", 110, 2, C_TEXT);
  net::forgetAll();
  delay(1500);
  ESP.restart();
}

// ---- Weather: fetched by the network task (netbg.cpp, weather.cpp) ----

static PropId weatherIcon(int code, bool day) {
  switch (wxKind(code)) {
    case WX_CLEAR: return day ? PROP_ICON_SUN : PROP_ICON_MOON;
    case WX_PARTLY: return day ? PROP_ICON_PARTLY_DAY : PROP_ICON_PARTLY_NIGHT;
    case WX_FOG: return PROP_ICON_FOG;
    case WX_RAIN: return PROP_ICON_RAIN;
    case WX_SNOW: return PROP_ICON_SNOW;
    case WX_STORM: return PROP_ICON_STORM;
    default: return PROP_ICON_CLOUD;
  }
}

// ---- Light sensor (GPIO 34): low readings mean a bright room ----

static void readLight(uint32_t now) {
  if (!HAS_LIGHT_SENSOR) return;
  static uint32_t next = 0;
  if ((int32_t)(now - next) < 0) return;
  next = now + 250;
  lightRaw = analogRead(LIGHT_PIN);
  lightF = lightF < 0 ? lightRaw : lightF + (lightRaw - lightF) * 0.08f;
}

static uint8_t dayLevel() {
  switch (cfg.bright) {
    case BR_LOW: return 60;
    case BR_MED: return 140;
    case BR_HIGH: return 255;
    default:  // Auto: follows the light sensor; without one ("Normal"), between Medium and High
      if (!HAS_LIGHT_SENSOR) return 200;
      return (uint8_t)(255 - sqrtf(constrain(lightF, 0.0f, 800.0f) / 800.0f) * 215);
  }
}

// ---- What the screen says ----

static const char *clockText(const tm &t, char (&hm)[6]) {  // "6:30" (AM or PM goes beside it) or "18:30"
  if (cfg.h24) snprintf(hm, sizeof hm, "%02d:%02d", t.tm_hour % 24, t.tm_min % 60);
  else snprintf(hm, sizeof hm, "%d:%02d", (t.tm_hour + 11) % 12 + 1, t.tm_min % 60);
  return hm;
}

static bool newYearsEve(const tm &t) {  // stays up past bedtime for midnight
  return (t.tm_mon == 11 && t.tm_mday == 31 && t.tm_hour >= 22) || (t.tm_mon == 0 && t.tm_mday == 1 && t.tm_hour == 0 && t.tm_min < 30);
}

static bool isNight(const tm &t) { return inNight(t.tm_hour * 60 + t.tm_min) && !newYearsEve(t); }

// Soda time at 10, 2 and 4.
static bool sodaTime(const tm &t) {
  return (t.tm_hour == 10 || t.tm_hour == 14 || t.tm_hour == 16) && t.tm_min < 15 && !isNight(t);
}

static bool countdownText(const tm &t, char *buf, size_t n) {
  long until;
  const long today = dayNumber(t);
  if (!dates.countdown[0] || !parseDate(dates.countdown, until) || until < today) return false;
  const long left = until - today;
  if (left == 0) snprintf(buf, n, "Today: %s!", dates.countdownName);
  else snprintf(buf, n, "%ld day%s until %s", left, left == 1 ? "" : "s", dates.countdownName);
  return true;
}

// Weather worth knowing about, in plain words.
static int weatherAlerts(const tm &t, char out[][40], int max) {
  int n = 0;
  if (!weather.daily) return 0;
  const bool F = cfg.fahrenheit;
  auto add = [&](const char *fmt, long v) {
    if (n < max) snprintf(out[n++], 40, fmt, v);
  };
  const Wx dk = wxKind(weather.dayCode);
  if (t.tm_hour < 20) {
    if (dk == WX_STORM) add("Thunderstorms today", 0);
    else if (dk == WX_SNOW) add("Snow today!", 0);
  }
  if (weather.hi[0] >= (F ? 105 : 40.5f) && t.tm_hour < 18) add("Extreme heat: %ld today", lroundf(weather.hi[0]));
  if (t.tm_hour >= 12 && weather.lo[1] <= (F ? 32 : 0)) add("Freezing tonight: low %ld", lroundf(weather.lo[1]));
  else if (t.tm_hour < 10 && weather.lo[0] <= (F ? 32 : 0)) add("Freezing this morning", 0);
  if (weather.gustMax >= (F ? 40 : 64) && t.tm_hour < 20)
    add(F ? "Windy: gusts to %ld mph" : "Windy: gusts to %ld km/h", lroundf(weather.gustMax));
  if (weather.uvMax >= 8 && t.tm_hour >= 8 && t.tm_hour < 16) add("Wear sunscreen today!", 0);
  return n;
}

static bool lastMinuteOfYear(const tm &t) { return t.tm_mon == 11 && t.tm_mday == 31 && t.tm_hour == 23 && t.tm_min == 59; }

// The line under the counter: greetings, soda time, the countdown and weather alerts take turns.
static void updateLine2(const tm &t, uint32_t now, bool force) {
  static uint32_t next = 0;
  static int idx = 0;
  if (!force && (int32_t)(now - next) < 0) return;
  next = now + 7000;
  const char *items[14];
  uint16_t colors[14];
  int n = 0;
  char cd[48], ny[40], al[3][40], hf[40], nm[40], sn[40], nd[48], nc[48];
  if (lastMinuteOfYear(t)) {
    snprintf(ny, sizeof ny, "New Year in %d seconds!", 60 - t.tm_sec);
    items[n] = ny;
    colors[n++] = C_YELLOW;
  } else {
    if (messages::unread()) {
      const char *s = messages::unread() > 1 ? "s" : "";
      snprintf(nm, sizeof nm, "New message%s! Tap %s", s, petName(petSkin()));
      if (strlen(nm) > 26) snprintf(nm, sizeof nm, "New message%s! Tap your pal", s);  // the line is 26 wide
      items[n] = nm;
      colors[n++] = C_PINK;
    }
    if (heartUntil && (int32_t)(millis() - heartUntil) < 0) {
      snprintf(hf, sizeof hf, heartFrom[0] ? "<3 from %s" : "Somebody sent a heart!", heartFrom);
      items[n] = hf;
      colors[n++] = C_PINK;
    }
    if (remOn) {  // a reminder has line 2 to itself until it's seen
      items[n] = remNow.text;
      colors[n++] = C_ALERT;
      if (alarmOn) {
        items[n] = "Tap: snooze  Hold: off";
        colors[n++] = C_YELLOW;
      }
      goto shown;
    }
    if (alarmAgain) {
      char hm[6];
      snprintf(sn, sizeof sn, "Snooze to %s. Tap: off", clockText(snoozeTo, hm));
      items[n] = sn;
      colors[n++] = C_ALERT;
      goto shown;
    }
    if (note[0] && (int32_t)(now - noteUntil) < 0) {
      items[n] = note;
      colors[n++] = C_YELLOW;
      goto shown;
    }
    note[0] = 0;
    if (house::palAway(nd, sizeof nd)) {
      items[n] = nd;
      colors[n++] = C_PINK;
      snprintf(nc, sizeof nc, "Tap to call %s", petName(petSkin()));
      items[n] = nc;
      colors[n++] = C_TEXT;
    }
    if (theme.greeting[0]) {
      items[n] = theme.greeting;
      colors[n++] = C_YELLOW;
    }
    if (theme.greeting2[0]) {
      items[n] = theme.greeting2;
      colors[n++] = C_YELLOW;
    }
    if (sodaTime(t)) {
      items[n] = SODA_CAP " time!";
      colors[n++] = C_PINK;
    }
    if (countdownText(t, cd, sizeof cd)) {
      items[n] = cd;
      colors[n++] = C_TEXT;
    }
    const int na = weatherAlerts(t, al, 3);
    for (int i = 0; i < na; i++) {
      items[n] = al[i];
      colors[n++] = C_ALERT;
    }
  }
shown:
  const int i = n ? idx++ % n : 0;
  const char *s = n ? items[i] : "";
  const uint16_t c = n ? colors[i] : C_TEXT;
  if (strcmp(s, line2) || c != line2Color) {
    snprintf(line2, sizeof line2, "%s", s);
    line2Color = c;
    topDirty = true;
  }
}

static float moonPhase(time_t now) {
  const double days = (double)(now - 947182440) / 86400.0;  // since the new moon of 2000-01-06
  double ph = fmod(days / 29.530588853, 1.0);
  return (float)(ph < 0 ? ph + 1 : ph);
}

// Where the pet is: the Room setting, or by the time of day and the weather.
static Room chooseRoomAlone(const tm &t, int minute, Wx k) {
  if (roomTest >= 0) return (Room)roomTest;
  const bool bedtime = !newYearsEve(t) && (inNight(minute) || inNight((minute + 30) % 1440));
  if (roomHeld >= 0) {
    if (!bedtime && (int32_t)(millis() - roomHeldUntil) < 0) return (Room)roomHeld;
    roomHeld = -1;  // back to the setting
  }
  switch (cfg.scene) {
    case SC_OUTSIDE: return ROOM_OUTSIDE;
    case SC_LIVING: return ROOM_LIVING;
    case SC_BEDROOM: return ROOM_BEDROOM;
    case SC_DINING: return ROOM_DINING;
    case SC_GAME: return ROOM_GAME;
    case SC_KITCHEN: return ROOM_KITCHEN;
    case SC_SHUFFLE: return isNight(t) ? ROOM_BEDROOM : (Room)((minute / 120 + t.tm_yday) % ROOM_COUNT);
    default: break;
  }
  if (bedtime) return ROOM_BEDROOM;  // and half an hour before
  if ((minute >= 12 * 60 && minute < 12 * 60 + 40) || (minute >= 18 * 60 + 30 && minute < 19 * 60 + 15)) return ROOM_DINING;  // lunch, dinner
  if ((minute >= cfg.wake && minute < cfg.wake + 45) || (minute >= 15 * 60 + 30 && minute < 16 * 60)) return ROOM_KITCHEN;  // breakfast, a snack
  const bool F = cfg.fahrenheit;
  const bool evening = minute >= weather.sunset + 60;
  const bool inside = k == WX_RAIN || k == WX_STORM || k == WX_SNOW ||  // cozy inside, watching it through the window
                      (weather.ok && (weather.temp >= (F ? 105 : 40.5f) || weather.temp <= (F ? 35 : 2))) || evening;
  if (!inside) return ROOM_OUTSIDE;
  // Games on weekend afternoons, Friday and Saturday nights, and an hour every other evening.
  const bool weekend = t.tm_wday == 0 || t.tm_wday == 6;
  if ((weekend && !evening) || (evening && (t.tm_wday == 5 || t.tm_wday == 6)) ||
      (evening && minute >= 20 * 60 && minute < 21 * 60 && t.tm_yday % 2 == 0))
    return ROOM_GAME;
  return ROOM_LIVING;
}

static bool roomFixed() { return roomTest >= 0 || roomHeld >= 0 || (cfg.scene != SC_AUTO && cfg.scene != SC_SHUFFLE); }

// The same, but the screens of one house (house.h) show different rooms.
static Room chooseRoom(const tm &t, int minute, Wx k) {
  const Room r = chooseRoomAlone(t, minute, k);
  if (roomFixed() || !(house::roomsTaken() >> r & 1) || (cfg.housePals == house::PALS_EACH && r == ROOM_BEDROOM)) return r;  // one each: both sleep in a bed
  for (const Room o : {ROOM_LIVING, ROOM_GAME, ROOM_OUTSIDE, ROOM_KITCHEN, ROOM_DINING})
    if (o != r && !(house::roomsTaken() >> o & 1)) return o;
  return r;
}

// Lunch or dinner when it gets to the dining room: what it's craving if that's a dish, else any dish.
static void serveMeal(uint32_t now);

static void tellAlarm(bool snooze) {  // the other board's rings too
  const uint8_t d[3] = {snooze, (uint8_t)alarmRem.minute, (uint8_t)(alarmRem.minute >> 8)};
  if (cfg.houseAlarm) house::tell(house::EV_ALARM, d, sizeof d);
}

static void touchPals(bool down, int x, int y, uint32_t now) {  // a finger is one pal's, not both's
  if (!mateTouch(down, x, y, now)) petTouch(down, x, y, now);
}

// A tap on the band that isn't the food. Two in a row on the same spot: the pet walks there, or,
// near either edge, out that side to the next room (for half an hour, then the setting again).
static void bandTap(int x, int y, uint32_t now) {
  static uint32_t lastAt = 0;
  static int lastX = -100;
  pageTourEvent(TE_PET, now);
  friendsTap(x, y, now);
  const bool forThat = remOn || (alarmAgain && now - snoozedAt > 20000);
  if (remOn) {  // got it
    remOn = false;
    petSay("Got it!", now, 3000);
    topDirty = true;
    if (cfg.houseAlarm) house::tell(house::EV_SEEN, nullptr, 0);
  }
  if (alarmAgain && now - snoozedAt > 20000) {  // up already: not with the tap that snoozed it
    alarmAgain = 0;
    tellAlarm(false);
    petSay("Alarm's off!", now, 3000);
    lastMin = -1;
  }
  const bool onMate = mateAt(x, y);
  if (petAway()) {  // it's called over from the other board
    if (!forThat && !onMate) house::palTap(now);
    return;
  }
  const bool onPet = onMate || (x >= petX() - 4 && x < petX() + 68);
  if (now - lastAt > 450 || abs(x - lastX) > 40 || onPet) {
    lastAt = now, lastX = x;
    return;
  }
  lastAt = 0;
  pageTourEvent(TE_WALK, now);
  if (x >= 30 && x < SCREEN_W - 30) {
    petWalkTo(x - 32, now);
    return;
  }
  if (house::palEdge(x < 30 ? -1 : 1, now)) return;  // that's the way to the other board
  int o = roomOrder(roomNext >= 0 ? (Room)roomNext : room) + (x < 30 ? -1 : 1);
  if (house::rooms()) {  // only this way on through the rooms, so around and around, past the ones on the other screens
    auto taken = [](int k) {
      for (int r = 0; r < ROOM_COUNT; r++)
        if (roomOrder((Room)r) == k) return (bool)(house::rooms() >> r & 1);
      return true;
    };
    for (int i = 0; i < ROOM_COUNT && taken(o); i++) o = (o + (x < 30 ? -1 : 1) + ROOM_COUNT) % ROOM_COUNT;
  }
  if (o < 0 || o >= ROOM_COUNT) {  // no door that way: it just goes over to look
    petWalkTo(x < 30 ? 0 : SCREEN_W, now);
    return;
  }
  for (int r = 0; r < ROOM_COUNT; r++)
    if (roomOrder((Room)r) == o) roomHeld = r;
  roomHeldUntil = millis() + 30 * 60000UL;
  lastMin = -1;  // the minute's update walks it out
}

// A reminder comes up: the screen wakes, the pet waves and says it (again every few minutes).
static void showReminder(uint32_t now) {
  remOn = true;
  remUntil = now + 30 * 60000UL;
  remNextSay = now + 1500;
  screenOff = false;
  brightUntil = now + 60000;
  if (page != PG_NONE && !pageFullScreen()) pageClose();
  petAct(ACT_WAVE, now);
  if (!remNow.ring) sound::play(sound::REMINDER);
  topDirty = true;
}

// An alarm: the same, but it rings (see loop) until she touches the screen.
static void alarmStart(uint32_t now) {
  remNow = alarmRem;
  showReminder(now);
  if (page != PG_NONE) pageClose();
  alarmOn = true;
  alarmAgain = 0;
  alarmFrom = alarmRing = now;
  Serial.println("alarm: ringing");
  lastMin = -1;
}

static void alarmEnd(bool snooze, uint32_t now, bool tell = true) {
  if (tell) tellAlarm(snooze);
  sound::stop();
  alarmOn = remOn = false;
  snoozedAt = now;
  alarmAgain = snooze ? (now + SNOOZE_MS) | 1 : 0;
  const time_t at = time(nullptr) + SNOOZE_MS / 1000;
  localtime_r(&at, &snoozeTo);
  petSay(snooze ? "Nine more minutes..." : "Good job!", now, 4000);
  lastMin = -1;
  topDirty = true;
}

// ---- The other board of a house (house.h) ----

void appNote(const char *s, uint32_t ms) {
  snprintf(note, sizeof note, "%s", s);
  noteUntil = millis() + ms;
  tm t;
  if (clockKnown() && getLocalTime(&t, 0)) updateLine2(t, millis(), true);
}

bool appBusy() { return page != PG_NONE || remOn || alarmOn || pendingLetter >= 0 || screenOff || dark; }

void appLetterDown() {
  if (pendingLetter < 0) return;
  petHoldLetter(false);
  pendingLetter = -1;
}

void appPalMoved() { lastMin = -1; }

void appHouseAlarm(bool snooze, int minute, uint32_t now) {
  if (alarmOn) {
    alarmEnd(snooze, now, false);
  } else if (alarmAgain) {
    if (snooze) return;  // snoozed on both at once
    alarmAgain = 0;
    lastMin = -1;
  } else {  // its clock is a little ahead: not here either, then
    stoppedMin = minute;
    stoppedAt = now;
    stoppedSnooze = snooze;
  }
}

void appHouseSeen() {
  if (!remOn || alarmOn) return;
  remOn = false;
  topDirty = true;
  lastMin = -1;
}

void appHouseScreen(bool off, uint32_t now) {
  if (alarmOn || page != PG_NONE) return;
  screenOff = off;
  if (!off) brightUntil = now + 60000;
}

static void userScreen(bool off) {  // she turned it off or on
  if (off == screenOff) return;
  screenOff = off;
  const uint8_t d = off;
  if (cfg.houseOff) house::tell(house::EV_SCREEN, &d, 1);
}

// The bowl and the can in the corner: food and a drink by turns (a dish at the table in the dining room).
static void foodTap(uint32_t now) {
  static bool food = true;
  pageTourEvent(TE_FOOD, now);
  if (food && room == ROOM_DINING) serveMeal(now);
  else if (food) petFeed(now);
  else petSoda(now);
  food = !food;
}

static void serveMeal(uint32_t now) {
  const int c = craving(), n = foodKindCount(FOOD_DISH);
  const int item = c >= 0 && food(c).kind == FOOD_DISH ? c : n ? foodIndex(FOOD_DISH, random(n)) : -1;
  if (item >= 0) petServe(item, now);
}

// Once a minute (and when the weather changes): the theme, the room, the pet's outfit, the sky,
// and whatever is due: greetings, fountains, soda time, friends, the card, letters.
static void minuteTick(const tm &t, uint32_t now) {
  const int minute = t.tm_hour * 60 + t.tm_min;
  const bool fresh = lastTick >= 0 && minute != lastTick;  // a new minute, not a redo
  lastTick = minute;
  theme = themeFor(t);
  const Wx k = weather.ok ? wxKind(weather.code) : WX_UNKNOWN;
  const bool day = minute >= weather.sunrise && minute < weather.sunset;
  const bool F = cfg.fahrenheit;
  const bool night = isNight(t);
  netbg::quiet(night);  // she's asleep: messages wait for morning anyway, so look less often
  petSetHat(theme.hat);
  petSetParty(theme.party);
  petSetWeather(k == WX_RAIN || k == WX_STORM, (k == WX_CLEAR || k == WX_PARTLY) && day && weather.temp >= (F ? 80 : 27));
  petSetCold(weather.ok && (weather.temp <= (F ? 50 : 10) || k == WX_SNOW));

  // A new room: the pet walks out toward it (the loop switches rooms once it's gone), or, when it
  // can't (asleep, a guest over), the room changes around it. A letter in its paws comes along.
  const Room r = chooseRoom(t, minute, k);
  bool moved = false;
  if (!roomSet) {
    room = r;
    roomSet = true;
  } else if (roomNext >= 0) {
    roomNext = r;  // still on its way out
  } else if (r != room && !petLeaving()) {  // leaving: to the other board, so the room waits
    if (!screenOff && !clockOnly && petLeave(roomOrder(r) > roomOrder(room), now, true)) {
      roomNext = r;
      roomLeftAt = now;
    } else {
      room = r;
      moved = true;
    }
  }
  SkyInfo s;
  s.minute = minute;
  s.sunrise = weather.sunrise;
  s.sunset = weather.sunset;
  s.code = weather.ok ? weather.code : -1;
  s.moon = moonPhase(time(nullptr));
  s.seed = t.tm_yday;
  s.deco = theme.deco;
  s.sphere = theme.sphere | (sodaTime(t) ? 1u << SPH_CAN : 0);
  s.fx = theme.fx | (k == WX_RAIN ? FX_RAIN : 0) | (k == WX_STORM ? FX_STORM | FX_RAIN : 0) | (k == WX_SNOW ? FX_SNOW : 0);
  s.rim = theme.rim;
  s.season = theme.season;
  s.room = room;
  s.snowGround = theme.snowGround || k == WX_SNOW;
  s.drones = theme.drones;
  s.droneNum = theme.droneNum;
  {  // what the plane's banner says today (CP437: 3 is a heart)
    static char lines[4][44];
    int n = 0;
    const char *nm = dates.herName;
    if (theme.special == SP_BIRTHDAY) snprintf(lines[n++], 44, nm[0] ? "Happy birthday, %s! \x03" : "Happy birthday! \x03", nm);
    if (theme.special == SP_ANNIVERSARY) snprintf(lines[n++], 44, "Happy anniversary! \x03");
    if (t.tm_mon == 1 && t.tm_mday == 14) snprintf(lines[n++], 44, "Happy Valentine's Day! \x03");
    if (herNameAt(0)[0]) {  // a new one each day, not while the plane is in the air
      snprintf(lines[n++], 44, "Hi %s! \x03", herNameAt(t.tm_yday));
      snprintf(lines[n++], 44, "Have a great day, %s!", herNameAt(t.tm_yday + 1));
    } else {
      snprintf(lines[n++], 44, "Hello down there! \x03");
      snprintf(lines[n++], 44, "Have a great day!");
    }
    if (n < 4) snprintf(lines[n++], 44, "Don't forget to drink water!");
    const char *ptr[4] = {lines[0], lines[1], lines[2], lines[3]};
    sceneSetBanners(ptr, min(n, 4), theme.special != SP_NONE);
  }
  sceneSet(s);
  petSetBed(sceneBedX());
  petSetGame(sceneGameX());
  if (moved) petEnter(now);

  TalkCtx tc;
  tc.minute = minute;
  tc.wake = cfg.wake;
  tc.bed = cfg.bed;
  tc.rain = k == WX_RAIN || k == WX_STORM;
  tc.snow = k == WX_SNOW;
  tc.hot = weather.ok && weather.temp >= (F ? 95 : 35);
  tc.cold = weather.ok && weather.temp <= (F ? 45 : 7);
  tc.windy = weather.ok && weather.gust >= (F ? 30 : 48);
  tc.uv = weather.uvMax >= 8;
  tc.theme = &theme;
  talkSet(tc);
  cravingsUpdate(now, !isNight(t), weather.ok && weather.temp >= (F ? 85 : 29), tc.cold, theme.culture);

  if (fresh) {
    if (minute == cfg.wake) {
      screenOff = false;  // good morning
      if (cfg.talk) petSay(talkLine(TK_MORNING), now, 8000, 2500);  // once it's awake
    } else if (cfg.talk && minute == (cfg.bed + 1410) % 1440) {
      petSay(talkLine(TK_BEDSOON), now);
    } else if (cfg.talk && minute == cfg.bed && !newYearsEve(t)) {
      petSay(talkLine(TK_NIGHT), now, 7000);
    }
    // The Bellagio fountains: every half hour in the afternoon (from noon on weekends, 3 PM on
    // weekdays), every 15 minutes from 8 PM.
    const int h = t.tm_hour, from = t.tm_wday == 0 || t.tm_wday == 6 ? 12 : 15;
    if (room == ROOM_OUTSIDE && !night && ((h >= from && h < 20 && t.tm_min % 30 == 0) || (h >= 20 && t.tm_min % 15 == 0))) {
      sceneFountains(now);
      if (cfg.talk && random(2)) petSay(talkLine(TK_FOUNTAIN), now, 4000, 1500);
    }
    if (fresh && reminders::due(t, remNow)) {
      house::reminderFired();
      if (!remNow.ring) {
        showReminder(now);
      } else {
        alarmRem = remNow;
        if (stoppedMin == remNow.minute && now - stoppedAt < 90000) {  // on the other board, already
          stoppedMin = -1;
          if (stoppedSnooze) alarmEnd(true, now, false);
        } else {
          alarmStart(now);
        }
      }
    }
    // Updates: once a night, at a minute after 3 AM that's this board's own. (The desktop app
    // keeps its own daily check: desktop/net_desk.cpp.)
#ifndef DESKTOP
    if (minute == 180 + (int)(ESP.getEfuseMac() % 60) && net::online() && ota::enabled() && cfg.otaAuto) runOta(true);
#endif
    if (t.tm_min == 0 && sodaTime(t) && !petAway()) petSoda(now);
    if (t.tm_mon == 0 && t.tm_mday == 1 && minute == 0) {  // midnight on New Year's
      static const char *const NY[] = {"Happy New Year!", "Woohoo!", "Best year yet!", "Cheers!", "Love you!"};
      petCelebrate(now);
      if (cfg.friends && !petAway()) friendsParty(now, 60000, NY, 5);
      else if (cfg.talk) petSay("Happy New Year!", now);
    }
    if (t.tm_min == 0) saveClock();  // a starting point for setting the clock after a power cut
  }

  friendsAllow(cfg.friends && !night && page != PG_CARD && !petAway() && !petLeaving(), theme.holiday, now);

  // Her birthday or your anniversary: a card stays up until she taps it.
  const bool hold = house::holdLetters(now);  // it may have been seen on the other board
  if (theme.special != SP_NONE && !night && !hold && !pageCardDone(dayNumber(t)) && (page == PG_NONE || page == PG_MENU)) {
    static const char *const BDAY[] = {"Happy birthday!", "Yay!", "Make a wish!", "Cake time!", "We love you!"};
    static const char *const ANNI[] = {"Happy anniversary!", "Love you two!", "Woohoo!", "So much love!", "Yay!"};
    pageOpenCard(now);
    if (cfg.friends && !petAway()) friendsParty(now, 0, theme.special == SP_BIRTHDAY ? BDAY : ANNI, 5);
    else petCelebrate(now);
  }

  // A letter that's arrived: the pet brings it in and holds it until she taps it.
  if (!night && heartWaiting) showHeart(now);
  if (!night && pendingLetter < 0 && page != PG_LETTER && !hold && !petAway() && !petLeaving()) {
    const int w = letters::waiting(t, cfg.wake);
    if (messages::waiting() >= 0) {
      pendingLetter = PENDING_MSG;
      petDeliver(now);
    } else if (w >= 0) {
      pendingLetter = w;
      petDeliver(now);
    }
  }
  topDirty = true;
}

// ---- Drawing the top of the screen (into the canvas, one strip at a time) ----

static void drawOffline(int y0) {  // Wi-Fi waves with a line through them
  const int x = MENU_X + 30, y = 20 - y0;
  for (int r = 3; r <= 11; r += 4) canvas.drawCircleHelper(x, y, r, 1 | 2, C_DIM);
  canvas.fillRect(x - 1, y - 1, 2, 2, C_DIM);
  canvas.drawLine(x - 9, y - 12, x + 7, y + 1, C_OUTLINE);
  canvas.drawLine(x - 8, y - 12, x + 8, y + 1, C_PINK);
  canvas.drawLine(x - 9, y - 11, x + 7, y + 2, C_PINK);
}

static void drawTopBar(const Canvas &cv, int y0, const tm &t, bool known) {
  if (known) {
    char date[20];
    snprintf(date, sizeof date, "%s %s %d", DAY_NAMES[t.tm_wday], MONTH_NAMES[t.tm_mon], t.tm_mday);
    outlinedText(canvas, date, 6, 8 - y0, 2, C_TEXT);
  }
  for (int i = 0; i < 3; i++) canvas.fillRect(MENU_X - 1, 8 + i * 6 - 1 - y0, 18, 4, C_OUTLINE);
  for (int i = 0; i < 3; i++) canvas.fillRect(MENU_X, 8 + i * 6 - y0, 16, 2, C_TEXT);
  if (!net::online()) drawOffline(y0);
  if (!weather.ok) return;

  // Right-aligned: icon, temperature, and today's (or after 6 PM, tomorrow's) forecast.
  char temp[8], fa[20] = "", fb[16] = "";
  snprintf(temp, sizeof temp, "%ld", lroundf(weather.temp));
  const int d = t.tm_hour >= 18 ? 1 : 0;
  if (weather.daily) {
    snprintf(fa, sizeof fa, d ? "Tmrw %ld/%ld" : "%ld/%ld", lroundf(weather.hi[d]), lroundf(weather.lo[d]));
    if (weather.rain[d] >= 20) snprintf(fb, sizeof fb, "%d%% rain", weather.rain[d]);
    else if (weather.rain[d] >= 0) snprintf(fb, sizeof fb, "no rain");
  }
  canvas.setTextSize(1);
  const int fw = weather.daily ? max(canvas.textWidth(fa), canvas.textWidth(fb)) : -6;
  canvas.setTextSize(2);
  const int tw = canvas.textWidth(temp);
  int x = 314 - fw - 6 - 8 - tw - 4 - 24;
  const int minute = t.tm_hour * 60 + t.tm_min;
  putProp(cv, weatherIcon(weather.code, minute >= weather.sunrise && minute < weather.sunset), x, 3 - y0);
  x += 28;
  outlinedText(canvas, temp, x, 8 - y0, 2, C_TEXT);
  x += tw;
  canvas.drawCircle(x + 3, 9 - y0, 3, C_OUTLINE);
  canvas.drawCircle(x + 3, 9 - y0, 1, C_OUTLINE);
  canvas.drawCircle(x + 3, 9 - y0, 2, C_TEXT);
  x += 14;
  if (weather.daily) {
    outlinedText(canvas, fa, x, 6 - y0, 1, C_TEXT);
    outlinedText(canvas, fb, x, 17 - y0, 1, weather.rain[d] >= 20 ? C_RAIN : C_DIM);
  }
}

static void drawClock(int y0, const tm &t, bool known) {
  canvas.setTextSize(7);
  if (!known) {  // no Wi-Fi yet and nobody has set it
    outlinedText(canvas, "--:--", (SCREEN_W - canvas.textWidth("--:--") + 7) / 2, CLOCK_Y - y0, 7, C_DIM);
    return;
  }
  if (lastMinuteOfYear(t) && t.tm_sec >= 50) {  // the countdown to midnight
    char n[4];
    snprintf(n, sizeof n, "%d", 60 - t.tm_sec);
    outlinedText(canvas, n, (SCREEN_W - canvas.textWidth(n) + 7) / 2, CLOCK_Y - y0, 7, C_YELLOW);
    return;
  }
  char hm[6];
  clockText(t, hm);
  const int w = canvas.textWidth(hm) - 7;  // the font leaves a blank column after each letter
  canvas.setTextSize(2);
  const int x = (SCREEN_W - w - (cfg.h24 ? 0 : 4 + canvas.textWidth("AM"))) / 2;
  outlinedText(canvas, hm, x, CLOCK_Y - y0, 7, C_TEXT);
  if (!cfg.h24) outlinedText(canvas, t.tm_hour < 12 ? "AM" : "PM", x + w + 4, CLOCK_Y + 40 - y0, 2, C_DIM);
}

static void drawCounter(const Canvas &cv, int y0, const tm &t) {
  const long today = dayNumber(t);
  long since;
  if (!parseDate(dates.since, since) || today < since) return;
  const long n = today - since;
  char buf[40];
  if (n > 0 && n % 100 == 0) snprintf(buf, sizeof buf, "Happy %ld days!", n);
  else snprintf(buf, sizeof buf, "%ld day%s together", n, n == 1 ? "" : "s");
  canvas.setTextSize(2);
  const int w = canvas.textWidth(buf) + 20, x = (SCREEN_W - w) / 2;
  drawHeartOutlined(cv, x, COUNTER_Y + 2 - y0, 2, C_PINK);
  outlinedText(canvas, buf, x + 20, COUNTER_Y - y0, 2, C_TEXT);
}

static void drawText2(int y0, int y, const char *s, uint16_t color) {
  if (!s[0]) return;
  canvas.setTextSize(2);
  const int size = canvas.textWidth(s) > SCREEN_W - 12 ? 1 : 2;
  canvas.setTextSize(size);
  outlinedText(canvas, s, (SCREEN_W - canvas.textWidth(s)) / 2, y + (size == 1 ? 4 : 0) - y0, size, color);
}

static void dumpRows(int rows) { Serial.write((const uint8_t *)canvas.getPointer(), rows * SCREEN_W * 2); }

static void redrawTop() {
  tm t = {};
  const bool known = clockKnown() && getLocalTime(&t, 0);
  for (int y0 = 0; y0 < BAND_Y; y0 += BAND_H) {
    const int rows = min(BAND_H, BAND_Y - y0);
    const Canvas cv{(uint16_t *)canvas.getPointer(), SCREEN_W, rows};
    scenePaint(cv, y0);
    if (page != PG_NONE) {
      pageDraw(y0);
    } else {
      drawTopBar(cv, y0, t, known);
      drawClock(y0, t, known);
      if (known) {
        drawCounter(cv, y0, t);
        drawText2(y0, LINE2_Y, line2, line2Color);
      } else {
        drawText2(y0, COUNTER_Y, "Tap here to set the time", C_YELLOW);
        drawText2(y0, LINE2_Y, net::count() ? "or wait for the Wi-Fi" : "or add Wi-Fi in the menu", C_DIM);
      }
    }
    canvas.pushSprite(0, y0, 0, 0, SCREEN_W, rows);
    if (shotStage == 2) dumpRows(rows);
  }
  if (shotStage == 2) shotStage = 0;
  topDirty = false;
}

static uint32_t bandUs = 0, bandSent = 0;  // a band frame's time and share of pixels sent, smoothed (serial "perf")

// Sending the band to the screen is most of a frame (60 KB over SPI, about 12 ms), and most of it
// is the same still skyline each time. So the band is split into 32x16 tiles, each frame's tiles
// are hashed, and only the ones that changed are sent (runs of them in a row go as one rectangle).
// Anything else that draws over the band sets bandFull so the next frame goes out whole.
constexpr int TILE_W = 32, TILE_H = 16, TILE_COLS = SCREEN_W / TILE_W, TILE_ROWS = (BAND_H + TILE_H - 1) / TILE_H;
static uint32_t tileHash[TILE_ROWS][TILE_COLS];
static uint32_t nextFullBand = 0;

static uint32_t hashTile(const uint16_t *buf, int col, int row) {
  uint32_t h = 2166136261u;
  const int y1 = min(BAND_H, (row + 1) * TILE_H);
  for (int y = row * TILE_H; y < y1; y++) {
    const uint32_t *p = (const uint32_t *)(buf + y * SCREEN_W + col * TILE_W);
    for (int i = 0; i < TILE_W / 2; i++) h = (h ^ p[i]) * 16777619u;
  }
  return h;
}

static void pushBand(uint32_t now) {
  const uint16_t *buf = (const uint16_t *)canvas.getPointer();
  if (bandFull || (int32_t)(now - nextFullBand) >= 0) {  // whole, now and then too, in case a hash ever collides
    canvas.pushSprite(0, BAND_Y);
    for (int r = 0; r < TILE_ROWS; r++)
      for (int c = 0; c < TILE_COLS; c++) tileHash[r][c] = hashTile(buf, c, r);
    bandFull = false;
    nextFullBand = now + 10000;
    bandSent = (bandSent * 15 + 100) / 16;
    return;
  }
  const bool swap = tft.getSwapBytes();
  tft.setSwapBytes(false);  // the sprite keeps its pixels byte-swapped already
  tft.startWrite();
  int sent = 0;
  for (int r = 0; r < TILE_ROWS; r++) {
    const int y0 = r * TILE_H, h = min(BAND_H, y0 + TILE_H) - y0;
    for (int c = 0; c < TILE_COLS;) {
      const uint32_t v = hashTile(buf, c, r);
      if (v == tileHash[r][c]) {
        c++;
        continue;
      }
      tileHash[r][c] = v;
      int c1 = c + 1;  // a run of changed tiles goes out as one rectangle
      for (; c1 < TILE_COLS; c1++) {
        const uint32_t w = hashTile(buf, c1, r);
        if (w == tileHash[r][c1]) break;
        tileHash[r][c1] = w;
      }
      const int x0 = c * TILE_W, w = (c1 - c) * TILE_W;
      tft.setAddrWindow(x0, BAND_Y + y0, w, h);
      for (int y = y0; y < y0 + h; y++) tft.pushPixels(buf + y * SCREEN_W + x0, w);
      sent += w * h;
      c = c1 + 1;  // c1 was unchanged
    }
  }
  tft.endWrite();
  tft.setSwapBytes(swap);
  bandSent = (bandSent * 15 + sent * 100 / (SCREEN_W * BAND_H)) / 16;
}

static void drawBand(uint32_t now) {
  const uint32_t t0 = micros();
  const Canvas cv{(uint16_t *)canvas.getPointer(), SCREEN_W, BAND_H};
  if (pageFullScreen()) {  // a letter: the band is part of the page
    if (!pageBandDirty() && shotStage != 1) return;
    pageDraw(BAND_Y);
    canvas.pushSprite(0, BAND_Y);
    bandFull = true;
  } else {
    sceneBandBack(canvas, now, !petEating(), !petDrinking());
    friendsDraw(canvas, now);
    mateDraw(canvas, now);
    petDraw(canvas, now);
    sceneBandFront(cv, now);
    friendsDrawBubbles(canvas, now);
    mateDrawBubble(canvas, now);
    petDrawBubble(canvas, now);
    pageTourBand(now);
    pushBand(now);
  }
  bandUs = (bandUs * 15 + (micros() - t0)) / 16;
  if (shotStage == 1) {  // the moving part first, so sending the top doesn't freeze it mid-shot
    dumpRows(BAND_H);
    shotStage = 2;
    topDirty = true;
  }
}

// "Clock only" at night: a dim clock on black, nothing moving.
static void drawClockOnly(const tm &t) {
  tft.fillScreen(TFT_BLACK);
  bandFull = true;
  char hm[6];
  clockText(t, hm);
  tft.setTextSize(7);
  const int w = tft.textWidth(hm) - 7;
  tft.setTextColor(rgb(150, 120, 190), TFT_BLACK);
  tft.setCursor((SCREEN_W - w) / 2, 84);
  tft.print(hm);
  if (cfg.h24) return;
  tft.setTextSize(2);
  tft.setTextColor(rgb(90, 70, 120), TFT_BLACK);
  const char *ap = t.tm_hour < 12 ? "AM" : "PM";
  tft.setCursor((SCREEN_W - tft.textWidth(ap)) / 2, 150);
  tft.print(ap);
}

// ---- Serial commands, for testing without waiting for the right day or weather ----
//   shot                       screenshot: "SHOT 320 240 146", then raw RGB565 rows 146-239, then rows 0-145
//                              (tools/cyd.py saves a PNG)
//   time 2026-12-25 20:30[:45] pretend it's then (until the next time sync)
//   wx 61 54 [64 47 30] / wx off   pretend the weather is this WMO code and temperature [and today's
//                              and tomorrow's high, low and chance of rain]
//   skin 2, act 16, feed, soda, deliver, party, visit, gang, fountain, say Hello!, talk 1
//   food / drinks, serve 3, crave 3 / crave -1   the menus, serve one (food.cpp order), force a craving
//   menu, tips, dress, rename, settings, wifi, settime, inbox, slots, card, close, tap 160 70
//   letters / letter 3         list the letters / open one
//   walk 40                    the pet walks to x 40
//   sky 0..4                   a banner plane, a blimp, balloons, a shooting star; 4 drones on/off
//   room 0..4 / room auto      outside, living room, bedroom, dining room, game room (walks there; never saved)
//   reset settings             Settings and pets (names, outfits, who lives here) back to this build's defaults; the card unthanked, no jackpots
//   reset wifi                 forgets every network and restarts, as when she first gets it
//   reset letters              every letter unread again (testing opens them)
//   sphere 3  / sphere -1      hold one Sphere picture (theme.h SphereImg) / take turns again
//   h24                        the 24-hour clock, or back (like flip)
//   flip                       the picture upside down, or back (not saved until the settings are)
//   sound 1..8, volume 0..3    plays one (sound.h Kind); how loud (settings.h SoundMode)
//   glow 0..5                  the light on the back (settings.h GlowMode; not saved until the settings are)
//   house / house call, go, test   the other board (house.h): its state / call the pal, send it over / check the lock
//   light, net, perf           light sensor, Wi-Fi state, frame time and free memory
//   pets / next                who lives here and who visits / switch to the next one that lives here
//   pack / pack verify / bandcheck   the asset pack / decode every frame / compare the screen with the band
//   api wifi {"ssid": ..., "pass": ...}   adds a network, as the phone page would
//   portal / portal lan        phone setup (lan: the page also answers on the home network, for testing)
//   demo                       made-up dates until the next restart, for screenshots
//   baud 921600                faster serial until the next restart (for anim)
//   anim 100 40                "ANIM 320 240 146 100", the top's rows 0-145 once, then 100 band frames
//                              (rows 146-239) drawn 40 ms apart on a stepped clock, so a GIF plays smoothly

static void runCommand(char *cmd, uint32_t now) {
  int a, b, c, d, e, s2 = 0;
  float f;
  if (!strcmp(cmd, "shot")) {
    Serial.printf("\nSHOT %d %d %d\n", SCREEN_W, 240, BAND_Y);
    shotStage = 1;
    return;
  }
  if (sscanf(cmd, "anim %d %d", &a, &b) == 2 && a > 0 && b > 0) {
    Serial.printf("\nANIM %d %d %d %d\n", SCREEN_W, 240, BAND_Y, a);
    animLeft = a;
    animStep = b;
    animNow = now;
    shotStage = 2;  // the top first
    topDirty = true;
    return;
  }
  if (sscanf(cmd, "baud %d", &a) == 1) {
    Serial.printf("ok %s\n", cmd);
    Serial.flush();
    Serial.updateBaudRate(a);
    return;
  }
  if (!strncmp(cmd, "say ", 4)) {
    petSay(cmd + 4, now);
  } else if (sscanf(cmd, "time %d-%d-%d %d:%d:%d", &a, &b, &c, &d, &e, &s2) >= 5) {
    tm t = {};
    t.tm_year = a - 1900;
    t.tm_mon = b - 1;
    t.tm_mday = c;
    t.tm_hour = d;
    t.tm_min = e;
    t.tm_sec = s2;
    t.tm_isdst = -1;
    esp_sntp_stop();  // or the next time sync undoes it; a restart brings the real time back
    timeval tv = {};  // tv_sec is a 32-bit long on Windows: set, not brace-initialized
    tv.tv_sec = mktime(&t);
    settimeofday(&tv, nullptr);
    lastMin = -1;
  } else if (!strcmp(cmd, "wx off")) {
    weatherHeld = false;
    nextWeather = now;
  } else if (sscanf(cmd, "wx %d %f", &a, &f) == 2) {
    float hi, lo;
    int rain;
    weather.code = a;
    weather.temp = f;
    weather.ok = weatherHeld = true;
    weather.daily = sscanf(cmd, "wx %*d %*f %f %f %d", &hi, &lo, &rain) == 3;
    for (int d = 0; d < 2 && weather.daily; d++) weather.hi[d] = hi, weather.lo[d] = lo, weather.rain[d] = rain;
    weather.dayCode = weather.daily ? a : -1;
    lastMin = -1;
  } else if (sscanf(cmd, "skin %d", &a) == 1) {
    petSetSkin(a, now);
  } else if (sscanf(cmd, "pair %d %d", &a, &b) == 2) {  // the first moves in with the second (pair 3 -1: 3 lives alone)
    petPair(a, b);
  } else if (!strncmp(cmd, "together", 8)) {  // something together now: 0 a drink, 1 play, 2 a hug, 3 talk
    mateTogether(cmd[8] ? atoi(cmd + 8) : -1, now);
  } else if (sscanf(cmd, "act %d", &a) == 1) {
    petAct(a, now);
  } else if (sscanf(cmd, "talk %d", &a) == 1) {
    const char *line = talkLine((TalkEvent)constrain(a, 0, (int)TK_BYE));
    Serial.printf("said: %s\n", line);
    petSay(line, now);
  } else if (!strcmp(cmd, "feed")) {
    petFeed(now);
  } else if (!strcmp(cmd, "soda")) {
    petSoda(now);
  } else if (!strncmp(cmd, "serve ", 6)) {
    petServe(atoi(cmd + 6), now);
  } else if (!strncmp(cmd, "crave ", 6)) {
    cravingSet(atoi(cmd + 6), now);
  } else if (!strcmp(cmd, "food") || !strcmp(cmd, "drinks")) {
    pageOpen(cmd[0] == 'f' ? PG_FOOD : PG_DRINKS, now);
  } else if (!strcmp(cmd, "deliver")) {
    if (letters::count()) {
      tm t;
      const int w = clockKnown() && getLocalTime(&t, 0) ? letters::waiting(t, cfg.wake) : -1;
      pendingLetter = w >= 0 ? w : 0;
    }
    petDeliver(now);
  } else if (!strcmp(cmd, "party")) {
    petCelebrate(now);
  } else if (!strcmp(cmd, "ota")) {  // checks, doesn't install
    runOta(false);
  } else if (!strcmp(cmd, "ota install")) {
    runOta(true);
  } else if (!strncmp(cmd, "msg ", 4)) {  // as if it came over ntfy: "msg Title|text" (UTF-8)
    netbg::Incoming in = {};
    const char *bar = strchr(cmd + 4, '|');
    snprintf(in.title, sizeof in.title, "%.*s", bar ? (int)(bar - cmd - 4) : 0, cmd + 4);
    snprintf(in.text, sizeof in.text, "%s", bar ? bar + 1 : cmd + 4);
    in.time = time(nullptr);
    tm lt;
    gotMessage(in, now, clockKnown() && getLocalTime(&lt, 0) && isNight(lt));
  } else if (!strcmp(cmd, "touchsetup")) {
    touchSetupStart();
  } else if (!strcmp(cmd, "where")) {
    Serial.printf("where: %s x %d, with %s x %d and %s x %d, room %d, page %d, unread %d, newest message %lu, now %lu, touch setup %d/%d\n", skinNick(petSkin()), petX(),
                  mateSkin() < 0 ? "nobody" : skinNick(mateSkin()), mateX(), mateSkin(1) < 0 ? "nobody" : skinNick(mateSkin(1)), mateX(1), (int)room,
                  (int)page, messages::unread(), messages::count() ? (unsigned long)messages::head(0).time : 0UL,
                  (unsigned long)time(nullptr), tsu.step, tsu.phase);
    for (int s = 0; s < skinCount(); s++)
      if (friendsHas(s)) Serial.printf("where: visiting: %s\n", skinNick(s));
  } else if (!strcmp(cmd, "heart")) {
    appSendHeart();
  } else if (!strncmp(cmd, "remind ", 7)) {  // shows one now (for testing)
    snprintf(remNow.text, sizeof remNow.text, "%s", cmd + 7);
    remNow.ring = 0;
    showReminder(now);
  } else if (!strncmp(cmd, "alarm ", 6)) {  // the same, ringing
    snprintf(alarmRem.text, sizeof alarmRem.text, "%s", cmd + 6);
    alarmRem.ring = 1;
    alarmStart(now);
  } else if (sscanf(cmd, "volume %d", &a) == 1) {  // until the settings change, like glow
    cfg.sound = constrain(a, 0, SND_COUNT - 1);
    cfg.speaker = true;
  } else if (!strcmp(cmd, "reminders")) {
    Serial.printf("reminders: %d", reminders::count());
    for (int i = 0; i < reminders::count(); i++) {
      const reminders::Reminder &r = reminders::get(i);
      Serial.printf(", %02d:%02d days %d %s \"%s\"", r.minute / 60, r.minute % 60, r.days, r.date, r.text);
    }
    Serial.println();
  } else if (sscanf(cmd, "walk %d", &a) == 1) {  // the pet walks to that x (its left edge)
    petWalkTo(a, now);
  } else if (sscanf(cmd, "sky %d", &a) == 1) {
    sceneSkyTest(a);
  } else if (!strcmp(cmd, "cities")) {
    Serial.printf("cities: now %d (%s)", sceneCity(), sceneCity() < 0 ? "Las Vegas" : assets::city(sceneCity()).name);
    for (int i = 0; i < assets::cities(); i++) Serial.printf(", %d %s", i, assets::city(i).name);
    Serial.println();
  } else if (sscanf(cmd, "city %d", &a) == 1) {  // until the settings change (never saved)
    sceneSetCity(a);
    topDirty = true;
  } else if (!strcmp(cmd, "pets") || !strcmp(cmd, "next")) {  // who lives here and who visits / the next one out
    if (!strcmp(cmd, "next")) petCycle(1, now);
    Serial.printf("pets: out %s, home", skinNick(petSkin()));
    for (int s = 0; s < skinCount(); s++)
      if (petLivesHere(s)) Serial.printf(" %s", petName(s));
    Serial.print(", visit");
    for (int s = 0; s < skinCount(); s++)
      if (petVisits(s)) Serial.printf(" %s", petName(s));
    Serial.println();
  } else if (sscanf(cmd, "sound %d", &a) == 1) {
    sound::play((sound::Kind)constrain(a, 0, sound::COUNT - 1));
  } else if (!strcmp(cmd, "house")) {
    house::debug("", now);
  } else if (!strncmp(cmd, "house ", 6)) {
    house::debug(cmd + 6, now);
  } else if (sscanf(cmd, "glow %d", &a) == 1) {
    cfg.glow = constrain(a, 0, GL_COUNT - 1);
  } else if (!strcmp(cmd, "h24")) {  // the 24-hour clock, or back
    cfg.h24 = !cfg.h24;
    lastMin = -1;
  } else if (!strcmp(cmd, "flip")) {
    cfg.flip = !cfg.flip;
    Serial.printf("flip: %s\n", cfg.flip ? "upside down" : "right way up");
  } else if (!strcmp(cmd, "visit")) {
    friendsVisit(now);
  } else if (!strcmp(cmd, "gang")) {
    static const char *const CHEER[] = {"Woohoo!", "Party time!", "Yay!", "Best day ever!", "Viva Las Vegas!"};
    friendsParty(now, 20000, CHEER, 5);
  } else if (!strcmp(cmd, "fountain")) {
    sceneFountains(now);
  } else if (!strcmp(cmd, "menu")) {
    pageOpen(PG_MENU, now);
  } else if (!strcmp(cmd, "tips")) {
    pageOpen(PG_TIPS, now);
  } else if (!strcmp(cmd, "dress")) {
    pageOpen(PG_OUTFIT, now);
  } else if (!strcmp(cmd, "rename")) {
    pageOpen(PG_NAME, now);
  } else if (!strcmp(cmd, "settings")) {
    pageOpen(PG_SET1, now);
  } else if (!strcmp(cmd, "wifi")) {
    pageOpen(PG_WIFI, now);
  } else if (!strcmp(cmd, "phone")) {
    pageOpen(PG_PHONE, now);
  } else if (!strcmp(cmd, "settime")) {
    pageOpen(PG_TIME, now);
  } else if (!strcmp(cmd, "inbox")) {
    pageOpen(PG_INBOX, now);
  } else if (!strcmp(cmd, "slots")) {
    pageOpen(PG_SLOTS, now);
  } else if (!strcmp(cmd, "card")) {
    if (theme.special == SP_NONE) theme.special = SP_BIRTHDAY;
    pageOpenCard(now);
  } else if (!strcmp(cmd, "letters")) {
    for (int i = 0; i < letters::count(); i++)
      Serial.printf("%d %s %s%s\n", i, letters::date(i), letters::title(i), letters::opened(i) ? " (opened)" : "");
  } else if (sscanf(cmd, "letter %d", &a) == 1) {
    pageOpenLetter(a, now, false);
  } else if (sscanf(cmd, "tap %d %d", &a, &b) == 2) {  // routed like a finger: pages, the bar, the food, the pet
    if (page != PG_NONE && (b < BAND_Y || pageFullScreen())) {
      pagePress(a, b, now);
      pageRelease(a, b, 100, now);
    } else if (b < TOP_H) {
      pageOpen(PG_MENU, now);
    } else if (a >= FOOD_X && b >= FOOD_Y) {
      foodTap(now);
    } else if (b >= BAND_Y) {  // like a finger: down, then the tap counts as it lifts
      touchPals(true, a, b, now - 120);
      bandTap(a, b, now);
      touchPals(false, a, b, now);
    }
  } else if (!strcmp(cmd, "room auto")) {
    roomTest = roomHeld = -1;
    lastMin = -1;
  } else if (sscanf(cmd, "room %d", &a) == 1) {
    roomTest = constrain(a, 0, ROOM_COUNT - 1);
    lastMin = -1;
  } else if (!strcmp(cmd, "reset letters")) {
    letters::resetOpened();
    messages::clear();
    pageTourReset();  // the tour comes back after the welcome letter
    house::lettersReset();
  } else if (!strcmp(cmd, "tour")) {
    pageStartTour(now);
  } else if (!strcmp(cmd, "reset wifi")) {  // and restarts
    resetWifiAndRestart();
  } else if (!strcmp(cmd, "reset settings")) {
    settingsReset();
    petReset(now);
    reminders::set(nullptr, 0);
    house::forget();
    remOn = alarmOn = false;
    alarmAgain = 0;
    lastMin = -1;
  } else if (!strcmp(cmd, "demo")) {
    dates = {"2024-06-01", "", "", "", "", ""};
    lastMin = -1;
  } else if (!strcmp(cmd, "light")) {
    if (HAS_LIGHT_SENSOR) Serial.printf("light sensor %d (smoothed %.0f), backlight %d\n", lightRaw, lightF, dayLevel());
    else Serial.printf("no light sensor on this board, backlight %d\n", dayLevel());
  } else if (!strcmp(cmd, "net")) {
    Serial.printf("%s, ip %s, %d saved, portal %d, phones %d\n", net::status(), WiFi.localIP().toString().c_str(),
                  net::count(), portal::on(), portal::phones());
  } else if (!strncmp(cmd, "bandcheck", 9)) {  // reads the band back from the screen and compares it with the last frame
    static uint16_t row[SCREEN_W];                 // ("bandcheck poke" changes one pixel first, to prove it would notice)
    uint16_t *buf = (uint16_t *)canvas.getPointer();
    if (strstr(cmd, "poke")) buf[40 * SCREEN_W + 100] ^= 0x0F0F;
    long bad = 0;
    int firstBad = -1;
    for (int y = 0; y < BAND_H; y++) {
      tft.readRect(0, BAND_Y + y, SCREEN_W, 1, row);
      for (int x = 0; x < SCREEN_W; x++)
        if (row[x] != swap16(buf[y * SCREEN_W + x]) && row[x] != buf[y * SCREEN_W + x]) {
          if (firstBad < 0) firstBad = y * SCREEN_W + x;
          bad++;
        }
    }
    Serial.printf("bandcheck: %ld of %d pixels differ (first at %d,%d)\n", bad, SCREEN_W * BAND_H, firstBad % SCREEN_W, firstBad / SCREEN_W);
  } else if (!strcmp(cmd, "pack")) {
    assets::debug();
  } else if (!strcmp(cmd, "pack verify")) {
    const uint32_t t0 = micros(), crc = skinVerify();
    Serial.printf("pack verify: crc %08lx in %lu us\n", (unsigned long)crc, (unsigned long)(micros() - t0));
  } else if (!strcmp(cmd, "api state")) {
    portal::debugState();
  } else if (!strncmp(cmd, "api city ", 9)) {
    portal::debugCity(cmd + 9);
  } else if (!strcmp(cmd, "langs")) {
    talkDebugMix();
  } else if (!strncmp(cmd, "api wifi ", 9)) {
    portal::debugWifi(cmd + 9);
    return;  // not echoed: there's a password in it
  } else if (!strncmp(cmd, "api save ", 9)) {
    portal::debugSave(cmd + 9);
  } else if (!strcmp(cmd, "portal")) {
    pageOpen(PG_PHONE, now);
  } else if (!strcmp(cmd, "portal lan")) {  // testing: the page answers on the home network too
    portal::allowLan(true);
    pageOpen(PG_PHONE, now);
  } else if (!strcmp(cmd, "perf")) {
    Serial.printf("band frame %lu us (%lu%% of it sent), free heap %lu, largest block %lu\n", (unsigned long)bandUs, (unsigned long)bandSent,
                  (unsigned long)ESP.getFreeHeap(), (unsigned long)ESP.getMaxAllocHeap());
  } else if (sscanf(cmd, "sphere %d", &a) == 1) {
    sceneShowSphere(a);
  } else if (!strcmp(cmd, "close")) {
    pageClose();
  } else {
    Serial.printf("? %s\n", cmd);
    return;
  }
  Serial.printf("ok %s\n", cmd);
}

static void handleSerial(uint32_t now) {
  static char buf[768];
  static int n = 0;
  while (Serial.available()) {
    const char ch = Serial.read();
    if (ch == '\r') continue;
    if (ch != '\n') {
      if (n < (int)sizeof buf - 1) buf[n++] = ch;
      continue;
    }
    buf[n] = 0;
    n = 0;
    runCommand(buf, now);
  }
}

// ---- Setup and the main loop ----

void setup() {
  Serial.begin(115200);
#ifndef DESKTOP
  net::scrub();
#endif
  pinMode(LED_R, OUTPUT);
  pinMode(LED_G, OUTPUT);
  pinMode(LED_B, OUTPUT);
  ledOff();
#ifndef DESKTOP
  glowBegin();
#endif
  sound::begin();
  pinMode(BOOT_BTN, INPUT_PULLUP);

  tft.init();
  tft.setRotation(1);
  ledcAttach(BACKLIGHT, 5000, 8);
  setBacklight(255);
  tft.fillScreen(C_BG);
  bandFull = true;
  touchSpi.begin(TOUCH_CLK, TOUCH_MISO, TOUCH_MOSI, TOUCH_CS);
  ts.begin(touchSpi);
  ts.setRotation(1);
  loadCal();
  settingsLoad();
#ifndef DESKTOP
  if (cfg.flip) applyFlip();
#endif
  reminders::begin();
  messages::begin();
  ota::begin();
  // Grab the screen buffer first, while memory is still in one big piece.
  canvas.setColorDepth(16);
  if (!canvas.createSprite(SCREEN_W, BAND_H)) Serial.println("no memory for the screen buffer");
  canvas.setTextWrap(false, false);
  assets::begin();  // the art, before anything draws it
  sceneBegin();
  applyCity();
  petBegin(BAND_Y, SCREEN_W);
  letters::begin();
  settingsApplyTime();  // the clock works in local time even before (or without) Wi-Fi

  drawArt(tft, (tft.width() - 42) / 2, 70, 6, HEART, HEART_ROWS, C_PINK);
  centerText("waking up...", 130, 2, C_TEXT);
  centerText("hold BOOT 10 s to forget Wi-Fi", 220, 1, C_DIM);

  net::begin();
  netbg::begin();
  house::begin();
  if (!net::count()) pageOpen(PG_PHONE, millis());  // nothing saved yet: phone setup
  tft.fillScreen(C_BG);
  bandFull = true;
  topDirty = true;
  Serial.printf("ready, free heap %lu\n", (unsigned long)ESP.getFreeHeap());
  if (!calSaved) touchSetupStart();  // first start: before anything else wants a tap
}

void loop() {
  static uint32_t bootDown = 0, touchStart = 0, lastTap = 0, lastFrame = 0;
  static bool bootWasDown = false, bootHint = false, wasTouching = false, swallow = false, longDone = false;
  static int startX = 0, startY = 0, endX = 0, endY = 0;
  const uint32_t now = millis();

  handleSerial(now);
  net::loop(now);
  portal::loop(now);
#ifndef DESKTOP
  if (cfg.flip != flipped) applyFlip();
#endif
  if (touchSetupLoop(now)) return;  // nothing else draws or takes a tap until it's done
  if (net::justConnected()) {
    settingsApplyTime();
    nextWeather = now;
    topDirty = true;
  }
  readLight(now);

  // BOOT button (on the back): a short press turns the screen off or on; hold 3 s and
  // let go for touch setup; hold 10 s to forget the Wi-Fi.
  const bool bootIsDown = digitalRead(BOOT_BTN) == LOW;
  if (bootIsDown && !bootWasDown) bootDown = now;
  const uint32_t held = now - bootDown;
  if (bootIsDown && held > 3000 && !bootHint) {
    bootHint = true;
    screenOff = false;
    setBacklight(255);
    tft.fillRect(0, 0, SCREEN_W, BAND_Y, C_BG);
    centerText("Let go now: touch setup", CLOCK_Y + 10, 2, C_YELLOW);
    centerText("Keep holding: forget Wi-Fi", CLOCK_Y + 36, 2, C_DIM);
  }
  if (bootIsDown && held > 10000) resetWifiAndRestart();
  if (!bootIsDown && bootWasDown) {
    if (alarmOn) alarmEnd(true, now);
    else if (held < 1000) userScreen(!screenOff);
    if (bootHint) touchSetupStart();
    bootHint = false;
  }
  bootWasDown = bootIsDown;

  // Touch. Top bar: menu. Clock: hold for the next pet, double-tap to turn the screen off.
  // Bowl: food and soda by turns. Anywhere else: the pet. Any touch hides the speech bubbles.
  int tx = 0, ty = 0;
  bool touching = readTouch(tx, ty);
  if (touching) {
    endX = tx;  // where the finger lifts is what a button or key tap means
    endY = ty;
  }
  if (touching && !wasTouching) {
    touchStart = now;
    startX = tx;
    startY = ty;
    longDone = false;
    petHush();
    friendsHush();
    mateHush();
    if (alarmOn) {
      alarmTouch = true;  // this touch is for the alarm
    } else if (screenOff || dark) {
      userScreen(false);
      swallow = true;  // this touch only wakes the screen
    } else if (page != PG_NONE && (ty < BAND_Y || pageFullScreen())) {
      pagePress(tx, ty, now);
    }
  }
  const bool onPage = page != PG_NONE && (startY < BAND_Y || pageFullScreen());
  const bool released = !touching && wasTouching;
  wasTouching = touching;
  const bool tap = released && now - touchStart < 400;
  if (touching) {
    brightUntil = now + 60000;
    touchedAt = now;
  }
  if (alarmTouch) {
    if (alarmOn && touching && now - touchStart > 1500) alarmEnd(false, now);
    if (released) {
      if (alarmOn) alarmEnd(true, now);
      alarmTouch = false;
    }
    touching = false;
  } else if (swallow) {
    if (released) swallow = false;
    touching = false;
  } else if (onPage) {
    if (released) pageRelease(endX, endY, now - touchStart, now);
    touching = false;
  } else {
    const bool onBar = startY < TOP_H, onClock = !onBar && startY < BAND_Y;
    const bool onFood = startX >= FOOD_X && startY >= FOOD_Y;
    if (touching && onClock && clockKnown() && !longDone && now - touchStart > 1200) {
      longDone = true;
      petCycle(1, now);
    }
    if (tap) {
      if (onBar) {
        pageOpen(PG_MENU, now);
      } else if (onClock && !clockKnown()) {
        pageOpen(PG_TIME, now);
      } else if (onFood) {
        foodTap(now);
      } else if (onClock) {
        if (now - lastTap < 450) {
          userScreen(true);
          lastTap = 0;
        } else {
          lastTap = now;
        }
      } else {
        bandTap(endX, endY, now);
      }
    }
    if (onBar || onFood || onClock || longDone) touching = false;
  }
  touchPals(touching, tx, ty, now);
  if (petLetterTapped() && pendingLetter >= 0) {
    if (pendingLetter == PENDING_MSG) pageOpenMessage(messages::waiting(), now, false);
    else pageOpenLetter(pendingLetter, now, false);
    pendingLetter = -1;
  }
  if (pendingLetter >= 0 && (pendingLetter == PENDING_MSG ? messages::waiting() < 0 : letters::opened(pendingLetter))) {  // read in the inbox
    petHoldLetter(false);
    pendingLetter = -1;
  }
  pageUpdate(now);
  if (alarmAgain && (int32_t)(now - alarmAgain) >= 0) alarmStart(now);
  if (alarmOn) {
    screenOff = false;
    brightUntil = now + 60000;
    if (now - alarmFrom > 10 * 60000UL) {
      alarmOn = false;  // nobody's here: it stays on line 2 like any reminder
      topDirty = true;
    } else if ((int32_t)(now - alarmRing) >= 0) {  // quiet at first, then the setting, then loud
      const uint32_t s = (now - alarmFrom) / 1000;
      sound::play(sound::ALARM, 1, s < 12 ? SND_QUIET : s < 30 ? max<int>(cfg.sound, SND_NORMAL) : SND_LOUD);
      petAct(ACT_WAVE, now);
      alarmRing = now + 2600;
    }
  }
  if (remOn && (int32_t)(now - remUntil) >= 0) {
    remOn = false;
    topDirty = true;
  } else if (remOn && (int32_t)(now - remNextSay) >= 0) {
    petSay(remNow.text, now, 15000);
    remNextSay = now + 3 * 60000UL;
  }

  if (ota::loop(now) && cfg.talk) petSay("I got an update!", now, 5000);
  if (otaWanted) {
    otaWanted = false;
    runOta(true);
  }

  // The weather comes from the network task: ask, and pick up the answer a few seconds later.
  static uint32_t weatherAsked = 0;
  if (net::online() && !weatherHeld && (int32_t)(now - nextWeather) >= 0 && (!weatherAsked || now - weatherAsked > 60000)) {
    netbg::askWeather();
    weatherAsked = now | 1;
  }
  Weather w;
  bool wOk;
  if (netbg::weather(w, wOk)) {
    weatherAsked = 0;
    nextWeather = now + (wOk ? 15 * 60 * 1000UL : 60 * 1000UL);
    if (wOk && !weatherHeld) {
      weather = w;
      lastMin = -1;  // recolor the sky, redraw the forecast
    }
  }
  netbg::Incoming msg;
  while (netbg::message(msg)) {
    tm lt;
    gotMessage(msg, now, clockKnown() && getLocalTime(&lt, 0) && isNight(lt));
  }
  bool sentOk;
  if (netbg::heartSent(sentOk)) petSay(sentOk ? "Sent! <3" : "It didn't go through. Wi-Fi?", now, 4000);  // a heart or a note
  // An HTTPS request on the network task borrows the band buffer (netbg.h): not while she's touching.
  if (netbg::wantsMemory() && !wasTouching) {
    canvas.deleteSprite();
    netbg::lendMemory(30000);
    screenBufferBack();
  }

  tm t = {};
  const bool known = clockKnown() && getLocalTime(&t, 0);
  bool night = false;
  if (known) {
    night = isNight(t);
    // The pet walked out of the room: the next one, and in it comes from the other side.
    if (roomNext >= 0 && (petOffstage() || !petLeaving() || now - roomLeftAt > 15000)) {
      const bool walked = petLeaving(), right = roomOrder((Room)roomNext) > roomOrder(room);
      room = (Room)roomNext;
      roomNext = -1;
      lastMin = -1;  // this loop: the new room's scene
      if (walked) {
        petEnterFrom(right ? -1 : 1, now);
        if (room == ROOM_DINING) serveMeal(now);
      }
    }
    if (t.tm_min != lastMin) {
      lastMin = t.tm_min;
      minuteTick(t, now);
      updateLine2(t, now, true);
      if (clockOnly) drawClockOnly(t);
    }
    if (lastMinuteOfYear(t) && t.tm_sec != lastSec) {  // the New Year countdown ticks every second
      lastSec = t.tm_sec;
      updateLine2(t, now, true);
      topDirty = true;
    }
    updateLine2(t, now, false);
  } else if (lastMin != -2) {
    lastMin = -2;  // no clock yet: show the prompt
    topDirty = true;
  }
  petSetSleepy(night);
  sound::quiet(night);
  {
    house::Here h = {};
    h.room = room;
    h.dark = dark || screenOff;
    h.night = night;
    h.bedSoon = known && inNight((t.tm_hour * 60 + t.tm_min + 30) % 1440);
    h.changing = roomNext >= 0;
    h.busy = page != PG_NONE || remOn || alarmOn || pendingLetter >= 0;
    h.fixed = roomFixed();
    h.touched = touchedAt;
    house::loop(h, now);
    static uint32_t avoid = 0;
    static bool away = false;
    if (avoid != house::roomsTaken() || away != petAway()) {  // another room here, maybe; and line 2
      avoid = house::roomsTaken();
      away = petAway();
      lastMin = -1;
    }
  }

  // Brightness: the setting (or the light sensor) by day; at night, what the Night setting says,
  // except for a minute after a touch.
  const bool idleNight = night && (int32_t)(now - brightUntil) >= 0 && page == PG_NONE;
  const bool wantClockOnly = idleNight && cfg.night == NM_CLOCK;
  if (wantClockOnly != clockOnly) {
    clockOnly = wantClockOnly;
    if (clockOnly) drawClockOnly(t);
    else topDirty = true;
  }
  uint8_t level = dayLevel();
  if (screenOff) level = 0;
  else if (idleNight) level = cfg.night == NM_OFF ? 0 : cfg.night == NM_CLOCK ? 14 : min<uint8_t>(level, NIGHT_BRIGHTNESS);
  setBacklight(level);
#ifndef DESKTOP
  glow(alarmOn || (cfg.glow != GL_OFF && !screenOff && !night), now);
#endif
  dark = level == 0 || clockOnly;
  if (topDirty && !bootHint && !clockOnly) redrawTop();

  if (animLeft > 0 && shotStage == 0) {  // capturing: one stepped frame per loop
    petUpdate(animNow);
    friendsUpdate(animNow);
    mateUpdate(animNow);
    drawBand(animNow);
    dumpRows(BAND_H);
    animNow += animStep;
    animLeft--;
  } else if (animLeft == 0) {
    petUpdate(now);
    friendsUpdate(now);
    mateUpdate(now);
    if (now - lastFrame >= 40 && (!dark || shotStage == 1)) {  // about 25 frames a second
      lastFrame = now;
      drawBand(now);
    }
  }
  delay(2);
}
