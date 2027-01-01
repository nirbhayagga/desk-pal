#include "pages.h"

#include <Arduino.h>
#include <Preferences.h>
#include "app.h"
#include "art.h"
#include "draw.h"
#include "friends.h"
#include "letters.h"
#include "messages.h"
#include "net.h"
#include "portal.h"
#include "food.h"
#include "qrcode.h"
#include "pet.h"
#include "defaults.h"
#include "settings.h"
#include "sound.h"
#include "skins.h"
#include "talk.h"
#ifdef DESKTOP
const char *deskSettingsUrl();  // desktop/shim/net_shims.cpp: where the settings page is
namespace host {
void openUrl(const char *url);
}
#endif

Page page = PG_NONE;

namespace {

constexpr int ROW_Y[4] = {24, 50, 76, 102}, ROW_H = 23, BOT_Y = 124, BOT_H = 21;
#ifdef DESKTOP  // no Wi-Fi to set up: both buttons open the settings in the browser
#define PHONE_LABEL "Browser"
#define WIFI_LABEL "Browser"
#define WIFI_PAGE PG_PHONE
#else
#define PHONE_LABEL "Phone"
#define WIFI_LABEL "Wi-Fi"
#define WIFI_PAGE PG_WIFI
#endif
constexpr int SCREEN_H = 240, TOP_ROWS = 146;

uint32_t until = 0;  // the page closes itself then (0: never)
bool cfgDirty = false, bandDirty = false;

// Held arrows repeat, faster the longer they're held.
int repRow = -1, repDir = 0, repCount = 0;
uint32_t repAt = 0;
bool pressUsed = false;

char nameBuf[sizeof cfg.owner] = "";
bool shiftOn = true, ownerName = false;  // the keyboard is naming her, not the pet
int forgetArm = -1;  // Wi-Fi: "Forget" asks once
tm editT = {};       // the Time page's working copy
Page timeBack = PG_SET2;
bool timeFromSettings = false;
int inboxIdx[64], inboxN = 0, inboxPage = 0;
// Letters, Send: a heart, a note typed on the keyboard, then the short notes (defaults.h), four
// to a page.
const char *const QUICK[] = {QUICK_NOTES};
constexpr int QUICK_N = sizeof QUICK / sizeof QUICK[0], SEND_N = QUICK_N + 2, NOTE_MAX = 80;
int sendPage = 0;
char noteBuf[NOTE_MAX + 1] = "";  // the note being typed (PG_WRITE: the name keyboard, with . ? !)
int letterNo = -1, msgNo = -1, letterPage = 0, letterPages = 1;  // a letter, or a message (messages.h)
uint16_t letterStart[32];
bool letterFromInbox = false;
long cardDay = -1;

// The slot machine: the result is decided when she spins, the reels stop one by one.
const PropId SYMBOLS[5] = {PROP_SL_SEVEN, PROP_SL_CHERRY, PROP_SL_BELL, PROP_SL_STAR, PROP_SL_HEART};
uint8_t reels[3] = {0, 1, 3};
uint32_t spinFrom = 0, lastSpinDraw = 0;
bool spinning = false;
bool phoneSaved = false;  // the phone page saved something since the QR page opened
int lastPhones = -1;
bool scrolling = false;  // a long title is scrolling: keep redrawing
uint32_t lastScrollDraw = 0;
const char *const TALK_NAMES[TALK_COUNT] = {"Off", "English", "Mixed"};
int jackpots = -1;
const char *slotMsg = "Spin to win!";
const uint32_t STOP_MS[3] = {900, 1400, 1900};

const char *const HAT_NAMES[HP_COUNT] = {"Auto",  "None",       "Santa", "Witch",   "Party",   "Hearts",
                                         "Nightcap", "Leprechaun", "Bunny", "Flowers", "Showgirl"};
const char *const PICK_NAMES[PK_COUNT] = {"Auto", "On", "Off"};
const char *const TAG_NAMES[TAG_COUNT] = {"Briefly", "Always"};
const char *const NIGHT_NAMES[NM_COUNT] = {"Dim", "Clock only", "Off"};
const char *const BRIGHT_NAMES[BR_COUNT] = {"Auto", "Low", "Medium", "High"};
const char *const SCENE_NAMES[SC_COUNT] = {"Auto", "Shuffle", "Outside", "Living room", "Bedroom", "Dining room", "Game room", "Kitchen"};
const char *const KEY_ROWS[3] = {"QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM"};

uint32_t timeoutFor(Page p) {
  switch (p) {
    case PG_NONE: case PG_CARD: case PG_PHONE: case PG_TOUR: return 0;
    case PG_NAME: case PG_TIME: case PG_WRITE: return 120000;
    case PG_LETTER: return 300000;
    default: return 45000;
  }
}

int stepperRows() {
  switch (page) {
    case PG_OUTFIT: case PG_SET1: case PG_TIME: return 4;
    case PG_SET2: return 3;
    default: return 0;
  }
}

void fmtMinute(int m, char *buf, size_t n) {
  const int h = m / 60 % 24, h12 = h % 12 ? h % 12 : 12;
  if (cfg.h24) snprintf(buf, n, "%02d:%02d", h, m % 60);
  else snprintf(buf, n, "%d:%02d %s", h12, m % 60, h < 12 ? "AM" : "PM");
}

int daysIn(int year, int mon) {
  static const uint8_t D[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
  return mon == 1 && leap ? 29 : D[mon];
}

// ---- drawing helpers ----

void button(int y0, int x, int y, int w, int h, const char *label, uint16_t color = C_TEXT, int r = 6) {
  canvas.fillRoundRect(x, y - y0, w, h, r, C_PANEL);
  canvas.drawRoundRect(x, y - y0, w, h, r, C_DIM);
  canvas.setTextSize(2);
  canvas.setTextColor(color);
  canvas.setCursor(x + (w - canvas.textWidth(label)) / 2, y - y0 + (h - 14) / 2);
  canvas.print(label);
}

void title(int y0, const char *s, const char *right = nullptr) {
  outlinedText(canvas, s, 4, 3 - y0, 2, C_YELLOW);
  canvas.setTextSize(2);
  const int end = 4 + canvas.textWidth(s);
  canvas.setTextSize(1);
  if (right && 316 - canvas.textWidth(right) >= end + 6)  // a long name: the title alone
    outlinedText(canvas, right, 316 - canvas.textWidth(right), 7 - y0, 1, C_DIM);
}

// Text too wide for its space slides across and back, with a pause at each end.
void scrollText(int y0, const char *s, int x, int y, int w, uint16_t color) {
  canvas.setTextSize(2);
  const int over = canvas.textWidth(s) - w;
  int off = 0;
  if (over > 0) {
    scrolling = true;
    const uint32_t pause = 1500, move = over * 1000 / 40;  // 40 pixels a second
    uint32_t t = millis() % (2 * (pause + move));
    if (t < pause) off = 0;
    else if ((t -= pause) < move) off = t * 40 / 1000;
    else if ((t -= move) < pause) off = over;
    else off = over - (t - pause) * 40 / 1000;
  }
  canvas.setViewport(x, y - y0, w, 18, false);
  outlinedText(canvas, s, x - off, y - y0, 2, color);
  canvas.resetViewport();
}

void stepper(int y0, int r, const char *label, const char *value, bool dim = false) {
  const int y = ROW_Y[r];
  outlinedText(canvas, label, 4, y + 4 - y0, 2, C_TEXT);
  button(y0, 98, y, 32, ROW_H, "<");
  button(y0, 284, y, 32, ROW_H, ">");
  canvas.setTextSize(2);
  outlinedText(canvas, value, 207 - canvas.textWidth(value) / 2, y + 4 - y0, 2, dim ? C_DIM : C_YELLOW);
}

void bottom2(int y0, const char *a, const char *b, uint16_t ca = C_TEXT, uint16_t cb = C_TEXT) {
  button(y0, 4, BOT_Y, 154, BOT_H, a, ca);
  button(y0, 162, BOT_Y, 154, BOT_H, b, cb);
}

void bottom3(int y0, const char *a, const char *b, const char *c, uint16_t ca = C_TEXT, uint16_t cc = C_TEXT) {
  button(y0, 4, BOT_Y, 101, BOT_H, a, ca);
  button(y0, 109, BOT_Y, 102, BOT_H, b);
  button(y0, 215, BOT_Y, 101, BOT_H, c, cc);
}

Canvas strip() { return Canvas{(uint16_t *)canvas.getPointer(), canvas.width(), canvas.height()}; }

// ---- pages ----

void drawMenu(int y0) {
  const int sk = petSkin();
  const bool custom = petCustomName(sk)[0];
  button(y0, 2, 1, 44, 24, "<");
  button(y0, 274, 1, 44, 24, ">");
  canvas.setTextSize(2);
  const char *name = petName(sk);
  outlinedText(canvas, name, (320 - canvas.textWidth(name)) / 2, (custom ? 1 : 6) - y0, 2, C_YELLOW);
  if (custom) {
    canvas.setTextSize(1);
    outlinedText(canvas, skinName(sk), (320 - canvas.textWidth(skinName(sk))) / 2, 17 - y0, 1, C_DIM);
  }
  tm t;
  int unread = 0;
  if (clockKnown() && getLocalTime(&t, 0)) {
    int idx[64];
    const int n = letters::inbox(t, cfg.wake, idx, 64);
    for (int i = 0; i < n; i++) unread += !letters::opened(idx[i]);
  }
  unread += messages::unread();
  char lt[16];
  snprintf(lt, sizeof lt, unread ? "Letters (%d)" : "Letters", unread);
  const char *labels[10] = {"Food", "Drinks", "Dress up", "Rename", lt, "Slots", "Settings", "Tips", "Screen off", "Close"};
  for (int i = 0; i < 10; i++)
    button(y0, i % 2 ? 162 : 4, 28 + (i / 2) * 24, 154, 21, labels[i],
           (i == 4 && unread) || (i < 2 && craving() >= 0 && food(craving()).kind == (i ? FOOD_DRINK : FOOD_DISH)) ? C_PINK : C_TEXT);
}

// Dishes or drinks, four to a row: the icon, then the name on one or two lines. What the pet
// is craving gets a heart.
constexpr int FOOD_Y = 22, FOOD_W = 79, FOOD_H = 33, FOOD_CELLS = 12;
int foodPage = 0;  // more than twelve (a pack can add some): eleven to a page, and "More"
// The item in a cell of the menu: -1 for none, -2 for "More".
int foodCell(FoodKind k, int cell) {
  const int n = foodKindCount(k);
  if (cell < 0 || cell >= FOOD_CELLS) return -1;
  if (n <= FOOD_CELLS) return cell < n ? cell : -1;
  if (cell == FOOD_CELLS - 1) return -2;
  const int i = foodPage * (FOOD_CELLS - 1) + cell;
  return i < n ? i : -1;
}
void drawFood(int y0, FoodKind k) {
  title(y0, k == FOOD_DISH ? "What's for dinner?" : "Something to drink?");
  const Canvas cv = strip();
  const int want = craving();
  if (foodPage * (FOOD_CELLS - 1) >= foodKindCount(k)) foodPage = 0;
  for (int cell = 0; cell < FOOD_CELLS; cell++) {
    const int i = foodCell(k, cell), x = 2 + (cell % 4) * FOOD_W, y = FOOD_Y + (cell / 4) * FOOD_H;
    if (i == -1) continue;
    if (i == -2) {
      canvas.fillRoundRect(x, y - y0, FOOD_W - 2, FOOD_H - 2, 5, C_PANEL);
      canvas.drawRoundRect(x, y - y0, FOOD_W - 2, FOOD_H - 2, 5, C_YELLOW);
      canvas.setTextSize(1);
      canvas.setTextColor(C_YELLOW);
      canvas.setCursor(x + 20, y - y0 + 12);
      canvas.print("More >");
      continue;
    }
    const int item = foodIndex(k, i);
    const FoodItem &f = food(item);
    canvas.fillRoundRect(x, y - y0, FOOD_W - 2, FOOD_H - 2, 5, C_PANEL);
    canvas.drawRoundRect(x, y - y0, FOOD_W - 2, FOOD_H - 2, 5, item == want ? C_PINK : C_DIM);
    const int tx = x + (k == FOOD_DISH ? 28 : 22);
    putProp(cv, f.icon, k == FOOD_DISH ? x + 14 : x + 11, k == FOOD_DISH ? y - y0 + 24 : y - y0 + 15);
    char a[24], b[24] = "";
    snprintf(a, sizeof a, "%s", f.label);
    const int fit = (x + FOOD_W - 4 - tx) / 6;
    if ((int)strlen(a) > fit) {  // two lines, split at the first space or after a hyphen
      char *sp = strchr(a, ' ');
      char *hy = strchr(a, '-');
      if (sp) {
        *sp = 0;
        snprintf(b, sizeof b, "%s", sp + 1);
      } else if (hy) {
        snprintf(b, sizeof b, "%s", hy + 1);
        hy[1] = 0;
      }
    }
    canvas.setTextSize(1);
    canvas.setTextColor(C_TEXT);
    canvas.setCursor(tx, y - y0 + (b[0] ? 8 : 12));
    canvas.print(a);
    if (b[0]) {
      canvas.setCursor(tx, y - y0 + 18);
      canvas.print(b);
    }
    if (item == want) drawHeartOutlined(cv, x + FOOD_W - 12, y - y0 + 3, 1, C_PINK);
  }
  bottom2(y0, "Back", k == FOOD_DISH ? (skinPerson(petSkin()) ? "Bento" : "Kibble") : SODA_CAP, C_TEXT, C_DIM);
}

void drawTips(int y0) {
  static const char *const TIPS[] = {"Tap or hold your pal: hi!", "Double-tap ground: come", "Double-tap a side: room",
                                     "Tap the corner: food, soda", "Hold the clock: new pal", "Double-tap clock: dark",
                                     "Got a letter? Tap your pal","Back button: screen off"};
  title(y0, "How to play");
  button(y0, 232, 1, 84, 20, "Tour", C_YELLOW);
  for (int i = 0; i < 8; i++) outlinedText(canvas, TIPS[i], 4, 22 + i * 15 - y0, 2, C_TEXT);
}

// ---- The quick tour ----
struct TourStep {
  const char *text;  // %s: the pet's name
  uint8_t target;    // 0 nothing, 1 the pet, 2 the bowl and the can (an arrow points there)
  int8_t waitFor;    // a TourEvent that moves it along by itself, or -1
};
const TourStep TOUR[] = {
    {"Hi, I'm %s! Tap me down there to say hi. Hold your finger on me for a cuddle.", 1, TE_PET},
    {"Double-tap the ground and I'll walk over. Double-tap near a side to go to the next room.", 0, TE_WALK},
    {"Tap the corner down there when I'm hungry: food first, then a drink.", 2, TE_FOOD},
    {"Hold your finger on the clock to switch to another pal. Double-tap it to turn the screen off.", 0, -1},
    {"The bar at the very top opens the menu: food, drinks, outfits, letters, slots and settings.", 0, -1},
    {"Now and then one of us brings you a letter. Tap whoever is holding it to read it.", 0, -1},
    {"That's the tour! It's under How to play in the menu any time. Have fun!", 0, -1},
};
constexpr int TOUR_N = sizeof TOUR / sizeof TOUR[0];
int tourStep = 0;
uint32_t tourNextAt = 0;  // a step she just did: on to the next one shortly
bool tourDid = false;

int tourState = -1;  // -1: not read yet

bool tourDone() {
  if (tourState < 0) {
    Preferences p;
    p.begin("ui", true);
    tourState = p.getBool("tour", false);
    p.end();
  }
  return tourState;
}

void tourFinish() {
  pageTourSeen();
  pageClose();
}

void drawTour(int y0) {
  char head[24], text[140];
  snprintf(head, sizeof head, "Quick tour %d/%d", tourStep + 1, TOUR_N);
  title(y0, head);
  snprintf(text, sizeof text, TOUR[tourStep].text, petName(petSkin()));
  canvas.setTextSize(2);
  int y = 26, n = 0;
  const char *s = text;
  while (*s && n < 5) {  // word wrap, 25 letters a line
    int len = strlen(s), cut = len;
    if (len > 25) {
      cut = 25;
      while (cut > 0 && s[cut] != ' ') cut--;
      if (!cut) cut = 25;
    }
    char line[27];
    snprintf(line, sizeof line, "%.*s", cut, s);
    outlinedText(canvas, line, 6, y - y0, 2, C_TEXT);
    s += cut;
    while (*s == ' ') s++;
    y += 19;
    n++;
  }
  if (tourDid) outlinedText(canvas, "Nice!", 6, y - y0, 2, C_YELLOW);
  else if (TOUR[tourStep].waitFor >= 0) outlinedText(canvas, "Try it, or tap Next.", 6, y - y0, 1, C_DIM);
  bottom2(y0, "Skip tour", tourStep + 1 < TOUR_N ? "Next" : "Done", C_DIM, C_YELLOW);
}

void tourNext(uint32_t now) {
  tourDid = false;
  tourNextAt = 0;
  if (++tourStep >= TOUR_N) tourFinish();
  else pageOpen(PG_TOUR, now);
}

}  // namespace

void pageStartTour(uint32_t now) {
  tourStep = 0;
  tourDid = false;
  tourNextAt = 0;
  pageOpen(PG_TOUR, now);
}

void pageTourEvent(TourEvent e, uint32_t now) {
  if (page != PG_TOUR || tourDid || TOUR[tourStep].waitFor != (int8_t)e) return;
  tourDid = true;
  tourNextAt = now + 1800;
  topDirty = true;
}

void pageTourBand(uint32_t now) {
  if (page != PG_TOUR || tourDid) return;
  const uint8_t t = TOUR[tourStep].target;
  if (!t) return;
  const int x = t == 1 ? petX() + 32 : 284, y = 2 + (int)((now / 140) % 4);  // bounces
  canvas.fillTriangle(x - 7, y + 6, x + 7, y + 6, x, y + 13, C_YELLOW);
  canvas.fillRect(x - 3, y, 7, 7, C_YELLOW);
  canvas.drawLine(x - 7, y + 6, x, y + 13, C_OUTLINE);
  canvas.drawLine(x + 7, y + 6, x, y + 13, C_OUTLINE);
}

bool pageTourDone() { return tourDone(); }

void pageTourSeen() {
  if (tourDone()) return;
  tourState = 1;
  Preferences p;
  p.begin("ui", false);
  p.putBool("tour", true);
  p.end();
}

void pageTourReset() {
  tourState = 0;
  Preferences p;
  p.begin("ui", false);
  p.remove("tour");
  p.end();
}

namespace {

void drawOutfit(int y0) {
  const int sk = petSkin();
  const Outfit o = petOutfit(sk);
  char t[32];
  snprintf(t, sizeof t, "%s's outfit", petName(sk));
  title(y0, t, "Auto: holidays, weather");
  stepper(y0, 0, "Hat", o.hat < HP_COUNT ? HAT_NAMES[o.hat] : petHatName(o.hat));
  stepper(y0, 1, "Scarf", skinNoScarf(sk) ? "None" : PICK_NAMES[o.scarf], skinNoScarf(sk));
  stepper(y0, 2, "Shades", PICK_NAMES[o.shades]);
  stepper(y0, 3, "Name", TAG_NAMES[o.tag]);
  bottom2(y0, "All auto", "Done");
}

void drawKeyboard(int y0) {
  canvas.fillRoundRect(6, 2 - y0, 308, 27, 6, C_PANEL);
  canvas.drawRoundRect(6, 2 - y0, 308, 27, 6, C_YELLOW);
  canvas.setTextSize(2);
  canvas.setCursor(14, 8 - y0);
  const bool note = page == PG_WRITE;
  const char *buf = note ? noteBuf : nameBuf;
  if (buf[0]) {
    const int len = strlen(buf);
    canvas.setTextColor(C_YELLOW);
    if (len > 23) {  // a long note: its end, where she's typing
      canvas.print("..");
      canvas.print(buf + len - 21);
    } else {
      canvas.print(buf);
    }
    canvas.setTextColor(C_TEXT);
    canvas.print("_");
  } else {
    canvas.setTextColor(C_DIM);
    canvas.print(note ? "Your note" : ownerName ? "Your name" : "Name for ");
    if (!note && !ownerName) canvas.print(skinName(petSkin()));
  }
  char k[2] = {0, 0};
  for (int row = 0; row < 3; row++) {
    const int y = 32 + row * 29, x0 = row == 0 ? 1 : row == 1 ? 17 : 49;
    for (int i = 0; KEY_ROWS[row][i]; i++) {
      k[0] = shiftOn ? KEY_ROWS[row][i] : (char)tolower(KEY_ROWS[row][i]);
      button(y0, x0 + i * 32, y, 30, 26, k, C_TEXT, 4);
    }
  }
  button(y0, 1, 90, 46, 26, shiftOn ? "ABC" : "abc", C_DIM, 4);
  button(y0, 273, 90, 46, 26, "Del", C_DIM, 4);
  if (note) {
    button(y0, 1, 119, 74, 26, "Cancel", C_DIM, 4);
    button(y0, 78, 119, 30, 26, ".", C_TEXT, 4);
    button(y0, 111, 119, 30, 26, "?", C_TEXT, 4);
    button(y0, 144, 119, 30, 26, "!", C_TEXT, 4);
    button(y0, 177, 119, 72, 26, "space", C_DIM, 4);
    button(y0, 252, 119, 67, 26, "Send", C_PINK, 4);
    return;
  }
  button(y0, 1, 119, 96, 26, "Cancel", C_DIM, 4);
  button(y0, 100, 119, 120, 26, "space", C_DIM, 4);
  button(y0, 223, 119, 96, 26, "Save", C_PINK, 4);
}

void drawSet1(int y0) {
  char bed[12], wake[12];
  fmtMinute(cfg.bed, bed, sizeof bed);
  fmtMinute(cfg.wake, wake, sizeof wake);
  title(y0, "Settings", "1 of 2");
  stepper(y0, 0, "Bedtime", bed);
  stepper(y0, 1, "Wake up", wake);
  stepper(y0, 2, "Night", NIGHT_NAMES[cfg.night]);
  stepper(y0, 3, "Bright", !HAS_LIGHT_SENSOR && cfg.bright == BR_AUTO ? "Normal" : BRIGHT_NAMES[cfg.bright]);
  bottom3(y0, PHONE_LABEL, "More", "Done");
}

void drawSet2(int y0) {
  title(y0, "Settings", "2 of 2");
  stepper(y0, 0, "Room", SCENE_NAMES[cfg.scene]);
  stepper(y0, 1, "Visits", cfg.friends ? "On" : "Off");
  stepper(y0, 2, "Bubbles", TALK_NAMES[cfg.talk % TALK_COUNT]);
  outlinedText(canvas, "Name", 4, ROW_Y[3] + 4 - y0, 2, C_TEXT);
  button(y0, 98, ROW_Y[3], 218, ROW_H, cfg.owner[0] ? cfg.owner : "(tap to add)", cfg.owner[0] ? C_YELLOW : C_DIM);
  bottom3(y0, WIFI_LABEL, "Set time", "Back");
}

void drawWifi(int y0) {
  title(y0, "Wi-Fi");
  char s[48];
  if (net::online()) snprintf(s, sizeof s, "Connected to %s", net::current());
  else snprintf(s, sizeof s, net::count() ? "Offline: trying these by turns" : "No saved networks yet");
  outlinedText(canvas, s, 80, 7 - y0, 1, net::online() ? C_GRASS : C_DIM);
  for (int i = 0; i < net::count() && i < 4; i++) {
    const bool cur = net::online() && !strcmp(net::ssid(i), net::current());
    scrollText(y0, net::ssid(i), 4, ROW_Y[i] + 4, 222, cur ? C_YELLOW : C_TEXT);
    button(y0, 232, ROW_Y[i], 84, ROW_H, forgetArm == i ? "Sure?" : "Forget", forgetArm == i ? C_PINK : C_DIM);
  }
  bottom2(y0, "Add Wi-Fi", "Back");
}

// The QR code that joins a phone to the board's setup Wi-Fi: drawn black on white, 3 or 4
// pixels a module, with the quiet border scanners need.
uint8_t qrBits[(45 * 45 + 7) / 8];
int qrSize = 0;

void qrKeep(esp_qrcode_handle_t q) {
  qrSize = min(esp_qrcode_get_size(q), 45);
  memset(qrBits, 0, sizeof qrBits);
  for (int y = 0; y < qrSize; y++)
    for (int x = 0; x < qrSize; x++)
      if (esp_qrcode_get_module(q, x, y)) qrBits[(y * qrSize + x) / 8] |= 1 << ((y * qrSize + x) % 8);
}

void makeQr() {
  esp_qrcode_config_t c = ESP_QRCODE_CONFIG_DEFAULT();
  c.display_func = qrKeep;
  c.max_qrcode_version = 7;
  c.qrcode_ecc_level = ESP_QRCODE_ECC_LOW;
  qrSize = 0;
  esp_qrcode_generate(&c, portal::qrText());
}

#ifdef DESKTOP
// The desktop app has no phone setup: the same settings page opens in the computer's browser.
void drawPhone(int y0) {
  outlinedText(canvas, "Settings", 8, 4 - y0, 2, C_YELLOW);
  if (!*deskSettingsUrl()) {  // the browser demo has no settings page
    outlinedText(canvas, "Settings live in the app for", 8, 28 - y0, 1, C_TEXT);
    outlinedText(canvas, "Windows, Mac and Linux (and on", 8, 38 - y0, 1, C_TEXT);
    outlinedText(canvas, "the board). This demo keeps nothing.", 8, 48 - y0, 1, C_TEXT);
    button(y0, 148, BOT_Y, 168, BOT_H, "Close", C_TEXT);
    return;
  }
  const char *lines[] = {"They're open in your browser. Change", "anything there and press Save: it", "shows up here right away."};
  for (int i = 0; i < 3; i++) outlinedText(canvas, lines[i], 8, 28 + i * 10 - y0, 1, C_TEXT);
  outlinedText(canvas, "No browser window? Open this:", 8, 70 - y0, 1, C_DIM);
  outlinedText(canvas, deskSettingsUrl(), 8, 81 - y0, 1, C_YELLOW);
  button(y0, 4, BOT_Y, 136, BOT_H, "Open again", C_TEXT);
  button(y0, 148, BOT_Y, 168, BOT_H, phoneSaved ? "Done" : "Close", phoneSaved ? C_PINK : C_TEXT);
}
#else
void drawPhone(int y0) {
  if (qrSize) {
    const int px = min(4, 134 / (qrSize + 4)), box = (qrSize + 4) * px;
    const int bx = 4, by = 4 + (134 - box) / 2;
    canvas.fillRect(bx, by - y0, box, box, TFT_WHITE);
    for (int y = 0; y < qrSize; y++)
      for (int x = 0; x < qrSize; x++)
        if (qrBits[(y * qrSize + x) / 8] & (1 << ((y * qrSize + x) % 8)))
          canvas.fillRect(bx + (x + 2) * px, by + (y + 2) * px - y0, px, px, TFT_BLACK);
  }
  const int x = 148;
  outlinedText(canvas, "Phone setup", x, 4 - y0, 2, C_YELLOW);
  const char *steps[] = {"1. Point your phone's", "   camera at the code", "2. Join its Wi-Fi", "3. The settings page", "   opens by itself"};
  for (int i = 0; i < 5; i++) outlinedText(canvas, steps[i], x, 24 + i * 10 - y0, 1, C_TEXT);
  outlinedText(canvas, "Or join by hand:", x, 78 - y0, 1, C_DIM);
  char b[40];
  snprintf(b, sizeof b, "Wi-Fi %s", portal::ssid());
  outlinedText(canvas, b, x, 89 - y0, 1, C_TEXT);
  snprintf(b, sizeof b, "Password %s", portal::pass());
  outlinedText(canvas, b, x, 99 - y0, 1, C_YELLOW);
  const int n = portal::phones();
  outlinedText(canvas, n ? "Phone connected!" : "Then open 192.168.4.1", x, 111 - y0, 1, n ? C_GRASS : C_DIM);
  button(y0, 148, BOT_Y, 168, BOT_H, phoneSaved ? "Done" : "Cancel", phoneSaved ? C_PINK : C_TEXT);
}
#endif

void drawTime(int y0) {
  char y[8], d[12], tm_[12];
  snprintf(y, sizeof y, "%d", editT.tm_year + 1900);
  tm w = editT;
  w.tm_isdst = -1;
  mktime(&w);
  snprintf(d, sizeof d, "%d %s", editT.tm_mday, DAY_NAMES[w.tm_wday]);
  fmtMinute(editT.tm_hour * 60 + editT.tm_min, tm_, sizeof tm_);
  title(y0, "Set the time", net::online() ? "Wi-Fi sets it too" : nullptr);
  stepper(y0, 0, "Year", y);
  stepper(y0, 1, "Month", MONTH_NAMES[editT.tm_mon]);
  stepper(y0, 2, "Day", d);
  stepper(y0, 3, "Time", tm_);
  bottom2(y0, "Cancel", "Save", C_TEXT, C_PINK);
}

// Inbox entries: a letter's number, or -2 - i for message i.
void msgDay(int i, char *d) {  // "2026-11-29", local time
  const time_t when = messages::head(i).time;
  tm t;
  localtime_r(&when, &t);
  strftime(d, 11, "%Y-%m-%d", &t);
}

void fillInbox() {
  tm t;
  int let[64];
  const int nl = clockKnown() && getLocalTime(&t, 0) ? letters::inbox(t, cfg.wake, let, 64) : 0, nm = messages::count();
  int i = 0, j = 0;
  inboxN = 0;
  while ((i < nl || j < nm) && inboxN < 64) {  // both lists are newest first: merge them
    char d[11] = "";
    if (j < nm) msgDay(j, d);
    const bool msg = j < nm && (i >= nl || strcmp(d, letters::date(let[i])) >= 0);
    inboxIdx[inboxN++] = msg ? -2 - j++ : let[i++];
  }
  inboxPage = constrain(inboxPage, 0, max(0, (inboxN - 1) / 4));
}

bool itemOpened(int k) { return k >= 0 ? letters::opened(k) : messages::head(-2 - k).opened; }

void itemTitle(int k, char *buf, size_t n) {  // a message without a title shows how it starts
  if (k >= 0) {
    snprintf(buf, n, "%s", letters::title(k));
    return;
  }
  snprintf(buf, n, "%s", messages::head(-2 - k).lead);
  for (char *c = buf; *c; c++)
    if (*c == '\n') *c = ' ';
}

void shortDate(const char *iso, char *buf, size_t n) {  // "2026-12-25" -> "Dec 25 '26"
  if (!strcmp(iso, letters::FIRST_DAY)) {
    snprintf(buf, n, "Day one");
    return;
  }
  int y = 0, m = 1, d = 1;
  sscanf(iso, "%d-%d-%d", &y, &m, &d);
  snprintf(buf, n, "%s %d '%02d", MONTH_NAMES[constrain(m, 1, 12) - 1], d, y % 100);
}

void drawInbox(int y0) {
  char r[24];
  snprintf(r, sizeof r, "%d letter%s", inboxN, inboxN == 1 ? "" : "s");
  title(y0, "Letters", r);
  if (!inboxN) {
    outlinedText(canvas, "No letters yet.", 4, 40 - y0, 2, C_TEXT);
    outlinedText(canvas, "They come on special", 4, 64 - y0, 2, C_DIM);
    outlinedText(canvas, "days. Your pal brings", 4, 82 - y0, 2, C_DIM);
    outlinedText(canvas, "them to you.", 4, 100 - y0, 2, C_DIM);
  }
  const Canvas cv = strip();
  for (int i = 0; i < 4; i++) {
    const int k = inboxPage * 4 + i;
    if (k >= inboxN) break;
    const int idx = inboxIdx[k], y = ROW_Y[i];
    canvas.fillRoundRect(2, y - y0, 316, ROW_H, 5, C_PANEL);
    if (!itemOpened(idx)) drawHeartOutlined(cv, 8, y + 6 - y0, 1, C_PINK);
    char d[16], day[11], name[64];
    if (idx < 0) msgDay(-2 - idx, day);
    if (idx < 0 && messages::head(-2 - idx).time < 1600000000) d[0] = 0;  // came before the clock was set
    else shortDate(idx >= 0 ? letters::date(idx) : day, d, sizeof d);
    itemTitle(idx, name, sizeof name);
    canvas.setTextSize(1);
    const int dw = canvas.textWidth(d);
    scrollText(y0, name, 22, y + 5, 314 - dw - 8 - 22, itemOpened(idx) ? C_TEXT : C_YELLOW);
    canvas.setTextSize(1);
    canvas.setTextColor(C_DIM);
    canvas.setCursor(314 - canvas.textWidth(d), y + 8 - y0);
    canvas.print(d);
  }
  const bool prev = inboxPage > 0, next = (inboxPage + 1) * 4 < inboxN;
  if (appHeartsOn()) {  // and a heart to send
    button(y0, 4, BOT_Y, 56, BOT_H, "<", prev ? C_TEXT : C_PANEL);
    button(y0, 64, BOT_Y, 92, BOT_H, "Back");
    button(y0, 160, BOT_Y, 100, BOT_H, "Send", C_PINK);
    button(y0, 264, BOT_Y, 52, BOT_H, ">", next ? C_TEXT : C_PANEL);
  } else {
    bottom3(y0, "<", "Back", ">", prev ? C_TEXT : C_PANEL, next ? C_TEXT : C_PANEL);
  }
}

void drawSend(int y0) {
  title(y0, "Send a note");
  const Canvas cv = strip();
  for (int i = 0; i < 4; i++) {
    const int k = sendPage * 4 + i, y = ROW_Y[i];
    if (k >= SEND_N) break;
    canvas.fillRoundRect(2, y - y0, 316, ROW_H, 5, C_PANEL);
    if (k == 0) {
      drawHeartOutlined(cv, 8, y + 6 - y0, 1, C_PINK);
      outlinedText(canvas, "A heart", 24, y + 4 - y0, 2, C_PINK);
    } else if (k == 1) {
      outlinedText(canvas, "Write a note...", 8, y + 4 - y0, 2, C_YELLOW);
    } else {
      outlinedText(canvas, QUICK[k - 2], 8, y + 4 - y0, 2, C_TEXT);
    }
  }
  const bool prev = sendPage > 0, next = (sendPage + 1) * 4 < SEND_N;
  bottom3(y0, "<", "Back", ">", prev ? C_TEXT : C_PANEL, next ? C_TEXT : C_PANEL);
}

// A letter fills the screen: 25 letters a line, 11 lines a page.
constexpr int L_COLS = 25, L_LINES = 11;

// The next line of the body from pos: fills out with whole words; returns where the next line starts.
int wrapLine(const char *s, int pos, char *out) {
  int n = 0, lastSpace = -1;
  while (s[pos + n] && s[pos + n] != '\n' && n < L_COLS) {
    if (s[pos + n] == ' ') lastSpace = n;
    n++;
  }
  int len = n, next = pos + n;
  if (s[pos + n] == '\n') {
    next = pos + n + 1;
  } else if (s[pos + n] && lastSpace > 0) {  // break at the last space
    len = lastSpace;
    next = pos + lastSpace + 1;
  }
  if (out) {
    memcpy(out, s + pos, len);
    out[len] = 0;
  }
  return next;
}

const char *docBody() { return msgNo >= 0 ? messages::text(msgNo) : letters::body(letterNo); }
int docLines() { return msgNo >= 0 && appHeartsOn() ? L_LINES - 2 : L_LINES; }  // room for the heart button

void layoutLetter() {
  const char *b = docBody();
  letterPages = 0;
  int pos = 0, line = 0;
  while (b[pos] && letterPages < 32) {
    if (line % docLines() == 0) letterStart[letterPages++] = pos;
    pos = wrapLine(b, pos, nullptr);
    line++;
  }
  if (!letterPages) letterStart[letterPages++] = 0;
}

void drawLetter(int y0) {
  const uint16_t paper = rgb(255, 248, 236), ink = rgb(64, 42, 74), rose = rgb(214, 62, 112);
  canvas.fillRect(0, -y0, 320, SCREEN_H, paper);
  canvas.drawRect(3, 3 - y0, 314, 234, rgb(255, 160, 190));
  canvas.drawRect(5, 5 - y0, 310, 230, rgb(255, 160, 190));
  if (letterNo < 0 && msgNo < 0) return;
  char t[26];
  if (msgNo >= 0) snprintf(t, sizeof t, "%s", messages::head(msgNo).titled ? messages::head(msgNo).lead : "A message for you");
  else snprintf(t, sizeof t, "%s", letters::title(letterNo));
  canvas.setTextSize(2);
  canvas.setTextColor(rose);
  canvas.setCursor(12, 12 - y0);
  canvas.print(t);
  char date[32];
  if (msgNo >= 0 && messages::head(msgNo).time < 1600000000) {
    date[0] = 0;  // came before the clock was set
  } else if (msgNo >= 0) {
    const time_t when = messages::head(msgNo).time;
    tm lt;
    localtime_r(&when, &lt);
    char at[12];
    fmtMinute(lt.tm_hour * 60 + lt.tm_min, at, sizeof at);
    snprintf(date, sizeof date, "%s %d, %d, %s", MONTH_NAMES[lt.tm_mon], lt.tm_mday, lt.tm_year + 1900, at);
  } else if (!strcmp(letters::date(letterNo), letters::FIRST_DAY)) {
    snprintf(date, sizeof date, "Day one");
  } else {
    int y = 0, m = 1, d = 1;
    sscanf(letters::date(letterNo), "%d-%d-%d", &y, &m, &d);
    snprintf(date, sizeof date, "%s %d, %d", MONTH_NAMES[constrain(m, 1, 12) - 1], d, y);
  }
  canvas.setTextSize(1);
  canvas.setTextColor(rgb(150, 120, 150));
  canvas.setCursor(12, 30 - y0);
  canvas.print(date);
  const char *b = docBody();
  int pos = letterStart[letterPage];
  char line[L_COLS + 1];
  canvas.setTextSize(2);
  canvas.setTextColor(ink);
  for (int i = 0; i < docLines() && b[pos]; i++) {
    pos = wrapLine(b, pos, line);
    canvas.setCursor(12, 44 + i * 16 - y0);
    canvas.print(line);
  }
  char foot[40];
  if (letterPage + 1 < letterPages) snprintf(foot, sizeof foot, "page %d of %d, tap for more", letterPage + 1, letterPages);
  else snprintf(foot, sizeof foot, letterPages > 1 ? "page %d of %d, tap to close" : "tap to close", letterPage + 1, letterPages);
  canvas.setTextSize(1);
  canvas.setTextColor(rgb(150, 120, 150));
  canvas.setCursor(308 - canvas.textWidth(foot), 224 - y0);
  canvas.print(foot);
  const Canvas cv = strip();
  if (msgNo >= 0 && appHeartsOn() && letterPage + 1 >= letterPages) {  // the last page: a heart back
    canvas.fillRoundRect(10, 196 - y0, 168, 26, 6, rgb(255, 214, 228));
    canvas.drawRoundRect(10, 196 - y0, 168, 26, 6, rose);
    canvas.setTextSize(2);
    canvas.setTextColor(rose);
    canvas.setCursor(42, 202 - y0);
    canvas.print("Send a <3");
    drawHeartOutlined(cv, 20, 203 - y0, 1, C_PINK);
    return;
  }
  drawHeartOutlined(cv, 14, 222 - y0, 1, C_PINK);
}

void drawSlots(int y0) {
  if (jackpots < 0) {
    Preferences p;
    p.begin("cfg", true);
    jackpots = p.getUShort("jack", 0);
    p.end();
  }
  char j[20];
  snprintf(j, sizeof j, "Jackpots: %d", jackpots);
  title(y0, "Lucky slots", j);
  const uint32_t now = millis();
  canvas.fillRoundRect(58, 22 - y0, 204, 76, 10, rgb(186, 32, 56));
  canvas.drawRoundRect(58, 22 - y0, 204, 76, 10, C_YELLOW);
  canvas.drawRoundRect(59, 23 - y0, 202, 74, 9, C_YELLOW);
  for (int k = 0; k < 14; k++) {  // bulbs around the machine
    const bool on = ((k + now / 150) % 3 == 0) == spinning;
    canvas.fillCircle(66 + k * 14, 26 - y0, 2, on ? C_YELLOW : rgb(140, 90, 40));
    canvas.fillCircle(66 + k * 14, 94 - y0, 2, on ? rgb(140, 90, 40) : C_YELLOW);
  }
  const Canvas cv = strip();
  for (int i = 0; i < 3; i++) {
    const int wx = 70 + i * 62, wy = 32;
    canvas.fillRect(wx, wy - y0, 56, 56, rgb(255, 252, 244));
    canvas.drawRect(wx - 1, wy - 1 - y0, 58, 58, C_OUTLINE);
    const Canvas clip = cv.clipped(wx, wy - y0, wx + 56, wy + 56 - y0);
    const int cx = wx + 28 - 3, cy = wy + 28 - 3 - y0;
    if (spinning && now - spinFrom < STOP_MS[i]) {
      const uint32_t t = now - spinFrom + i * 37;
      const int sym = (t / 90 + i) % 5, off = (int)(t % 90) * 56 / 90;
      putProp(clip, SYMBOLS[sym], cx, cy + off, false, 3);
      putProp(clip, SYMBOLS[(sym + 1) % 5], cx, cy + off - 56, false, 3);
    } else {
      putProp(clip, SYMBOLS[reels[i]], cx, cy, false, 3);
    }
  }
  canvas.setTextSize(2);
  outlinedText(canvas, slotMsg, (320 - canvas.textWidth(slotMsg)) / 2, 102 - y0, 2,
               strstr(slotMsg, "JACKPOT") ? C_YELLOW : C_TEXT);
  bottom2(y0, spinning ? "..." : "Spin", "Back", C_PINK);
}

void spin(uint32_t now) {
  const int r = random(100);
  if (r < 8) {  // three of a kind; sevens are the rarest
    const uint8_t s = random(4) == 0 ? 0 : 1 + random(4);
    reels[0] = reels[1] = reels[2] = s;
  } else if (r < 40) {  // two of a kind
    const uint8_t a = random(5);
    uint8_t b;
    do b = random(5);
    while (b == a);
    const int odd = random(3);
    for (int i = 0; i < 3; i++) reels[i] = i == odd ? b : a;
  } else {
    reels[0] = random(5);
    do reels[1] = random(5);
    while (reels[1] == reels[0]);
    do reels[2] = random(5);
    while (reels[2] == reels[0] || reels[2] == reels[1]);
  }
  spinning = true;
  spinFrom = now;
  slotMsg = "Good luck!";
}

void spinDone(uint32_t now) {
  spinning = false;
  topDirty = true;
  const bool three = reels[0] == reels[1] && reels[1] == reels[2];
  const bool two = reels[0] == reels[1] || reels[1] == reels[2] || reels[0] == reels[2];
  if (three) {
    slotMsg = reels[0] == 0 ? "JACKPOT! Triple seven!" : "JACKPOT!";
    jackpots++;
    Preferences p;
    p.begin("cfg", false);
    p.putUShort("jack", jackpots);
    p.end();
    petCelebrate(now);
    sound::play(sound::JACKPOT);
    if (cfg.talk) petSay(talkLine(TK_JACKPOT), now, 4000, 600);
  } else if (two) {
    slotMsg = "Two of a kind!";
    petAct(ACT_HAPPY, now);
    sound::play(sound::WIN);
    if (cfg.talk && random(2)) petSay(talkLine(TK_WIN), now, 3000);
  } else {
    static const char *const MISS[] = {"So close!", "Spin again!", "Next one's lucky!"};
    slotMsg = MISS[random(3)];
  }
}

void drawCard(int y0) {
  const uint16_t panel = rgb(255, 238, 244), rose = rgb(218, 58, 116), ink = rgb(120, 46, 86);
  canvas.fillRoundRect(6, 3 - y0, 308, 140, 14, panel);
  canvas.drawRoundRect(6, 3 - y0, 308, 140, 14, C_PINK);
  canvas.drawRoundRect(8, 5 - y0, 304, 136, 12, C_PINK);
  const Canvas cv = strip();
  drawHeartOutlined(cv, 16, 12 - y0, 2, C_PINK);
  drawHeartOutlined(cv, 290, 12 - y0, 2, C_PINK);
  drawHeartOutlined(cv, 16, 116 - y0, 2, C_PINK);
  drawHeartOutlined(cv, 290, 116 - y0, 2, C_PINK);
  char a[24], b[32], c[32] = "";
  if (theme.special == SP_ANNIVERSARY) {
    snprintf(a, sizeof a, "Happy");
    snprintf(b, sizeof b, "anniversary!");
    if (theme.years > 0) snprintf(c, sizeof c, "%d year%s together", theme.years, theme.years == 1 ? "" : "s");
  } else if (dates.herName[0]) {
    snprintf(a, sizeof a, "Happy birthday,");
    snprintf(b, sizeof b, "%s!", dates.herName);
  } else {
    snprintf(a, sizeof a, "Happy");
    snprintf(b, sizeof b, "birthday!");
  }
  canvas.setTextColor(rose);
  for (int k = 0; k < 2; k++) {
    const char *s = k ? b : a;
    canvas.setTextSize(3);
    if (canvas.textWidth(s) > 290) canvas.setTextSize(2);
    canvas.setCursor((320 - canvas.textWidth(s)) / 2, 22 + k * 30 - y0);
    canvas.print(s);
  }
  canvas.setTextSize(2);
  canvas.setTextColor(ink);
  if (c[0]) {
    canvas.setCursor((320 - canvas.textWidth(c)) / 2, 84 - y0);
    canvas.print(c);
  }
  const char *hint = "Tap to say thank you";
  canvas.setTextColor(C_PINK);
  canvas.setCursor((320 - canvas.textWidth(hint)) / 2, 114 - y0);
  canvas.print(hint);
}

// ---- taps ----

void step(int row, int dir, int count, uint32_t now) {
  switch (page) {
    case PG_OUTFIT: {
      const int sk = petSkin();
      Outfit o = petOutfit(sk);
      auto turn = [dir](uint8_t &v, int n) { v = (v + dir + n) % n; };
      if (row == 0) turn(o.hat, petHatPicks());
      else if (row == 1 && !skinNoScarf(sk)) turn(o.scarf, PK_COUNT);
      else if (row == 2) turn(o.shades, PK_COUNT);
      else if (row == 3) turn(o.tag, TAG_COUNT);
      petSetOutfit(sk, o, now);
      break;
    }
    case PG_SET1:
      if (row == 0) cfg.bed = (cfg.bed + dir * 15 + 1440) % 1440;
      else if (row == 1) cfg.wake = (cfg.wake + dir * 15 + 1440) % 1440;
      else if (row == 2) cfg.night = (cfg.night + dir + NM_COUNT) % NM_COUNT;
      else cfg.bright = (cfg.bright + dir + BR_COUNT) % BR_COUNT;
      cfgDirty = true;
      break;
    case PG_SET2:
      if (row == 0) cfg.scene = (cfg.scene + dir + SC_COUNT) % SC_COUNT;
      else if (row == 1) cfg.friends = !cfg.friends;
      else if (row == 2) cfg.talk = (cfg.talk + dir + TALK_COUNT) % TALK_COUNT;
      cfgDirty = true;
      break;
    case PG_TIME: {
      if (row == 0) editT.tm_year = constrain(editT.tm_year + dir, 124, 199);
      else if (row == 1) editT.tm_mon = (editT.tm_mon + dir + 12) % 12;
      else if (row == 2) {
        const int n = daysIn(editT.tm_year + 1900, editT.tm_mon);
        editT.tm_mday = (editT.tm_mday - 1 + dir + n) % n + 1;
      } else {
        const int by = count > 24 ? 30 : count > 8 ? 10 : 1;
        int m = editT.tm_hour * 60 + editT.tm_min;
        m = ((m + dir * by) % 1440 + 1440) % 1440;
        if (by > 1 && dir > 0) m -= m % by;  // land on round numbers
        editT.tm_hour = m / 60;
        editT.tm_min = m % 60;
      }
      editT.tm_mday = min(editT.tm_mday, daysIn(editT.tm_year + 1900, editT.tm_mon));
      break;
    }
    default:
      break;
  }
  topDirty = true;
}

// The keyboard while it writes a note (PG_WRITE): the letters as for a name, a bottom row with
// . ? ! on it, and a capital only at the start of a sentence.
void noteTap(int x, int y, uint32_t now) {
  int len = strlen(noteBuf);
  char ch = 0;
  if (y < 31) return;
  if (y < 60) {
    if (x >= 1 && (x - 1) / 32 < 10) ch = KEY_ROWS[0][(x - 1) / 32];
  } else if (y < 89) {
    if (x >= 17 && (x - 17) / 32 < 9) ch = KEY_ROWS[1][(x - 17) / 32];
  } else if (y < 118) {
    if (x < 48) {
      shiftOn = !shiftOn;
    } else if (x >= 272) {
      if (len) noteBuf[--len] = 0;
      shiftOn = !len;
    } else if ((x - 48) / 32 < 7) {
      ch = KEY_ROWS[2][(x - 48) / 32];
    }
  } else if (x < 76) {
    pageOpen(PG_SEND, now);  // cancel
    return;
  } else if (x < 110) {
    ch = '.';
  } else if (x < 143) {
    ch = '?';
  } else if (x < 176) {
    ch = '!';
  } else if (x < 250) {
    ch = ' ';
  } else {
    while (len && noteBuf[len - 1] == ' ') noteBuf[--len] = 0;
    if (len && appSendNote(noteBuf)) pageClose();  // too soon after the last one: it stays, to tap again
    return;
  }
  if (!ch || len >= NOTE_MAX) return;
  const bool mark = ch == '.' || ch == '?' || ch == '!';
  if ((ch == ' ' || mark) && !len) return;                  // not at the start
  if (ch == ' ' && noteBuf[len - 1] == ' ') return;         // one space at a time
  noteBuf[len++] = mark || ch == ' ' || shiftOn ? ch : (char)tolower(ch);
  noteBuf[len] = 0;
  const char before = len > 1 ? noteBuf[len - 2] : 0;
  shiftOn = ch == ' ' && (before == '.' || before == '?' || before == '!');
}

void keyTap(int x, int y, uint32_t now) {
  if (page == PG_WRITE) {
    noteTap(x, y, now);
    return;
  }
  int len = strlen(nameBuf);
  char ch = 0;
  if (y < 31) return;
  if (y < 60) {
    if (x >= 1 && (x - 1) / 32 < 10) ch = KEY_ROWS[0][(x - 1) / 32];
  } else if (y < 89) {
    if (x >= 17 && (x - 17) / 32 < 9) ch = KEY_ROWS[1][(x - 17) / 32];
  } else if (y < 118) {
    if (x < 48) {
      shiftOn = !shiftOn;
    } else if (x >= 272) {
      if (len) nameBuf[--len] = 0;
      shiftOn = !len || nameBuf[len - 1] == ' ';
    } else if ((x - 48) / 32 < 7) {
      ch = KEY_ROWS[2][(x - 48) / 32];
    }
  } else if (x < 99) {
    pageOpen(ownerName ? PG_SET2 : PG_MENU, now);  // cancel
    return;
  } else if (x < 222) {
    ch = ' ';
  } else {
    while (len && nameBuf[len - 1] == ' ') nameBuf[--len] = 0;
    if (ownerName) {
      snprintf(cfg.owner, sizeof cfg.owner, "%s", nameBuf);
      cfgDirty = true;
      pageOpen(PG_SET2, now);
    } else {
      petSetName(petSkin(), nameBuf, now);
      pageOpen(PG_MENU, now);
    }
    return;
  }
  if (ch && len < (ownerName ? (int)sizeof cfg.owner - 1 : PET_NAME_MAX) && !(ch == ' ' && (!len || nameBuf[len - 1] == ' '))) {
    nameBuf[len++] = ch == ' ' || shiftOn ? ch : (char)tolower(ch);
    nameBuf[len] = 0;
    shiftOn = ch == ' ';
  }
}

void cardDone(long day) {
  cardDay = day;
  Preferences p;
  p.begin("cfg", false);
  p.putLong("ack", cardDay);
  p.end();
}

void cardTap(uint32_t now) {
  tm t;
  if (getLocalTime(&t, 0)) cardDone(dayNumber(t));
  friendsEnd(now);
  petCelebrate(now);
  if (cfg.talk) petSay("Love you!", now, 4000, 800);
  pageClose();
}

void tap(int x, int y, uint32_t now) {
  const bool bottom = y >= BOT_Y - 2;
  const int row = y < ROW_Y[0] ? -1 : min(3, (y - ROW_Y[0]) / 26);
  switch (page) {
    case PG_MENU: {
      if (y < 27) {
        if (x < 60) petCycle(-1, now);
        else if (x > 260) petCycle(1, now);
        return;
      }
      const int i = min(4, (y - 27) / 24) * 2 + (x >= 160);
      switch (i) {
        case 0: pageOpen(PG_FOOD, now); break;
        case 1: pageOpen(PG_DRINKS, now); break;
        case 2: pageOpen(PG_OUTFIT, now); break;
        case 3: ownerName = false; pageOpen(PG_NAME, now); break;
        case 4: pageOpen(PG_INBOX, now); break;
        case 5: pageOpen(PG_SLOTS, now); break;
        case 6: pageOpen(PG_SET1, now); break;
        case 7: pageOpen(PG_TIPS, now); break;
        case 8: screenOff = true; pageClose(); break;
        default: pageClose(); break;
      }
      return;
    }
    case PG_TIPS:
      if (y < 24 && x >= 232) pageStartTour(now);
      else pageOpen(PG_MENU, now);
      return;
    case PG_TOUR:
      if (!bottom) return;
      if (x < 160) tourFinish();
      else tourNext(now);
      return;
    case PG_OUTFIT:
      if (!bottom) return;
      if (x < 160) {
        Outfit o;
        o.tag = petOutfit(petSkin()).tag;
        petSetOutfit(petSkin(), o, now);
      } else {
        pageOpen(PG_MENU, now);
      }
      return;
    case PG_NAME: case PG_WRITE: keyTap(x, y, now); return;
    case PG_FOOD: case PG_DRINKS: {
      const FoodKind k = page == PG_FOOD ? FOOD_DISH : FOOD_DRINK;
      if (bottom) {
        if (x < 160) {
          pageOpen(PG_MENU, now);
        } else {
          if (k == FOOD_DISH) petFeed(now);
          else petSoda(now);
          pageClose();
        }
        return;
      }
      if (y < FOOD_Y) return;
      const int i = foodCell(k, ((y - FOOD_Y) / FOOD_H) * 4 + min(3, (x - 2) / FOOD_W));
      if (i == -2) {
        foodPage = (foodPage + 1) * (FOOD_CELLS - 1) < foodKindCount(k) ? foodPage + 1 : 0;
        topDirty = true;
      } else if (i >= 0) {
        petServe(foodIndex(k, i), now);
        pageClose();
      }
      return;
    }
    case PG_SET1:
      if (bottom) {
        if (x < 107) pageOpen(PG_PHONE, now);
        else if (x < 213) pageOpen(PG_SET2, now);
        else pageClose();
      }
      return;
    case PG_SET2:
      if (row == 3 && !bottom && x >= 92) {
        ownerName = true;
        pageOpen(PG_NAME, now);
      } else if (bottom) {
        if (x < 107) pageOpen(WIFI_PAGE, now);
        else if (x < 213) {
          timeFromSettings = true;
          pageOpen(PG_TIME, now);
        } else {
          pageOpen(PG_SET1, now);
        }
      }
      return;
    case PG_WIFI:
      if (bottom) {
        if (x >= 160) pageOpen(PG_SET2, now);
        else pageOpen(PG_PHONE, now);
      } else if (row >= 0 && row < net::count() && x >= 228) {
        if (forgetArm == row) {
          net::forget(row);
          forgetArm = -1;
        } else {
          forgetArm = row;
        }
      } else {
        forgetArm = -1;
      }
      return;
    case PG_PHONE:
      if (bottom && x >= 144) {
        portal::stop();
        pageClose();
      }
#ifdef DESKTOP
      else if (bottom && x < 140 && *deskSettingsUrl()) host::openUrl(deskSettingsUrl());
#endif
      return;
    case PG_TIME:
      if (!bottom) return;
      if (x >= 160) clockSetLocal(editT);
      if (timeBack == PG_NONE) pageClose();
      else pageOpen(timeBack, now);
      return;
    case PG_INBOX:
      if (bottom) {
        const bool hearts = appHeartsOn();
        const int prevEnd = hearts ? 60 : 107, nextStart = hearts ? 260 : 213;
        if (x < prevEnd && inboxPage > 0) inboxPage--;
        else if (x >= nextStart && (inboxPage + 1) * 4 < inboxN) inboxPage++;
        else if (hearts && x >= 158 && x < nextStart) pageOpen(PG_SEND, now);
        else if (x >= prevEnd && x < (hearts ? 158 : nextStart)) pageOpen(PG_MENU, now);
      } else if (row >= 0 && inboxPage * 4 + row < inboxN) {
        const int k = inboxIdx[inboxPage * 4 + row];
        if (k >= 0) pageOpenLetter(k, now, true);
        else pageOpenMessage(-2 - k, now, true);
      }
      return;
    case PG_SEND:
      if (bottom) {
        if (x < 107 && sendPage > 0) sendPage--;
        else if (x >= 213 && (sendPage + 1) * 4 < SEND_N) sendPage++;
        else if (x >= 107 && x < 213) pageOpen(PG_INBOX, now);
      } else if (row >= 0 && sendPage * 4 + row < SEND_N) {  // back to the pet, to see it go
        const int k = sendPage * 4 + row;
        if (k == 1) {
          pageOpen(PG_WRITE, now);
          return;
        }
        if (k == 0) appSendHeart();
        else appSendNote(QUICK[k - 2]);
        pageClose();
      }
      return;
    case PG_LETTER:
      if (letterPage + 1 < letterPages) {
        letterPage++;
        bandDirty = true;
      } else if (msgNo >= 0 && appHeartsOn() && x < 186 && y >= 190) {  // "Send a <3": back to the pet, to see it go
        appSendHeart();
        if (letterFromInbox) pageOpen(PG_INBOX, now);
        else pageClose();
      } else if (letterNo >= 0 && !strcmp(letters::date(letterNo), letters::FIRST_DAY) && letters::firstDayDone() && !tourDone()) {
        pageStartTour(now);  // after the welcome letter, the first time: the quick tour
        petAct(ACT_WAVE, now);
      } else if (letterFromInbox) {
        pageOpen(PG_INBOX, now);
      } else {
        pageClose();
        petAct(ACT_LOVE, now);
      }
      return;
    case PG_SLOTS:
      if (!bottom) return;
      if (x >= 160) pageOpen(PG_MENU, now);
      else if (!spinning) spin(now);
      return;
    case PG_CARD: cardTap(now); return;
    default: return;
  }
}

}  // namespace

void pageOpen(Page p, uint32_t now) {
  if (p != page && (p == PG_FOOD || p == PG_DRINKS)) foodPage = 0;
  if (cfgDirty && p != PG_SET1 && p != PG_SET2) {
    settingsSave();
    cfgDirty = false;
  }
  if (page == PG_PHONE && p != PG_PHONE && portal::on()) portal::stop();
  if (page == PG_LETTER || p == PG_LETTER) bandDirty = true;
  page = p;
  forgetArm = -1;
  repRow = -1;
  const uint32_t t = timeoutFor(p);
  until = t ? now + t : 0;
  topDirty = true;
  switch (p) {
    case PG_NAME:
      snprintf(nameBuf, sizeof nameBuf, "%s", ownerName ? cfg.owner : petCustomName(petSkin()));
      shiftOn = !nameBuf[0];
      break;
    case PG_PHONE:
      portal::start(now);
      makeQr();
      phoneSaved = false;
      lastPhones = -1;
      break;
    case PG_TIME: {
      time_t base = clockKnown() ? time(nullptr) : clockLastSaved();
      if (base < 1767225600) base = 1767225600 + 12 * 3600;  // 2026-01-01, noon
      localtime_r(&base, &editT);
      editT.tm_sec = 0;
      timeBack = timeFromSettings ? PG_SET2 : PG_NONE;
      timeFromSettings = false;
      break;
    }
    case PG_INBOX: fillInbox(); break;
    case PG_SEND: sendPage = 0; break;
    case PG_WRITE:
      noteBuf[0] = 0;
      shiftOn = true;
      break;
    case PG_SLOTS: slotMsg = "Spin to win!"; break;
    default: break;
  }
}

void pageClose() { pageOpen(PG_NONE, millis()); }

void pageRedraw() { topDirty = bandDirty = true; }

void pageOpenLetter(int i, uint32_t now, bool fromInbox) {
  if (i < 0 || i >= letters::count()) return;
  letterNo = i;
  msgNo = -1;
  letterPage = 0;
  letterFromInbox = fromInbox;
  layoutLetter();
  letters::markOpened(i);
  pageOpen(PG_LETTER, now);
}

void pageOpenMessage(int i, uint32_t now, bool fromInbox) {
  if (i < 0 || i >= messages::count()) return;
  msgNo = i;
  letterNo = -1;
  letterPage = 0;
  letterFromInbox = fromInbox;
  layoutLetter();
  messages::markOpened(i);
  pageOpen(PG_LETTER, now);
}

void pageOpenCard(uint32_t now) { pageOpen(PG_CARD, now); }

long pageCardDay() {
  if (cardDay < 0) {
    Preferences p;
    p.begin("cfg", true);
    cardDay = p.getLong("ack", 0);
    p.end();
  }
  return cardDay;
}

bool pageCardDone(long day) { return pageCardDay() == day; }

void pageCardSeen(long day, uint32_t now) {
  if (day <= pageCardDay()) return;
  cardDone(day);
  if (page != PG_CARD) return;
  friendsEnd(now);
  pageClose();
}

bool pageFullScreen() { return page == PG_LETTER; }

bool pageBandDirty() {
  const bool d = bandDirty;
  bandDirty = false;
  return d;
}

void pageDraw(int y0) {
  if (page == PG_LETTER) {
    drawLetter(y0);
    return;
  }
  canvas.fillRect(0, -y0, 320, TOP_ROWS, C_BG);
  if (y0 == 0) scrolling = false;
  switch (page) {
    case PG_TIPS: drawTips(y0); break;
    case PG_TOUR: drawTour(y0); break;
    case PG_FOOD: drawFood(y0, FOOD_DISH); break;
    case PG_DRINKS: drawFood(y0, FOOD_DRINK); break;
    case PG_OUTFIT: drawOutfit(y0); break;
    case PG_NAME: case PG_WRITE: drawKeyboard(y0); break;
    case PG_SET1: drawSet1(y0); break;
    case PG_SET2: drawSet2(y0); break;
    case PG_WIFI: drawWifi(y0); break;
    case PG_PHONE: drawPhone(y0); break;
    case PG_TIME: drawTime(y0); break;
    case PG_INBOX: drawInbox(y0); break;
    case PG_SEND: drawSend(y0); break;
    case PG_SLOTS: drawSlots(y0); break;
    case PG_CARD: drawCard(y0); break;
    default: drawMenu(y0); break;
  }
}

void pageUpdate(uint32_t now) {
  if (page == PG_NONE) return;
  if (page == PG_TOUR && tourNextAt && (int32_t)(now - tourNextAt) >= 0) tourNext(now);
  if (until && (int32_t)(now - until) >= 0) {
    pageClose();
    return;
  }
  if (page == PG_PHONE) {
    if (!portal::on()) {  // Done on the phone, or 10 minutes with nobody using it
      pageClose();
      return;
    }
    if (portal::justSaved()) {
      phoneSaved = true;
      topDirty = true;
    }
    if (portal::phones() != lastPhones) {
      lastPhones = portal::phones();
      topDirty = true;
    }
  }
  if (scrolling && now - lastScrollDraw >= 60) {
    lastScrollDraw = now;
    topDirty = true;
  }
  if (page == PG_SLOTS && spinning) {
    if (now - spinFrom >= STOP_MS[2]) spinDone(now);
    else if (now - lastSpinDraw >= 50) {
      lastSpinDraw = now;
      topDirty = true;
    }
  }
  if (repRow >= 0 && (int32_t)(now - repAt) >= 0) {
    step(repRow, repDir, ++repCount, now);
    repAt = now + (repCount > 8 ? 70 : 120);
    if (until) until = now + timeoutFor(page);
  }
}

void pagePress(int x, int y, uint32_t now) {
  pressUsed = false;
  if (until) until = now + timeoutFor(page);
  const int rows = stepperRows();
  for (int r = 0; r < rows; r++)
    if (y >= ROW_Y[r] - 1 && y < ROW_Y[r] + ROW_H + 2 && x >= 92) {
      repRow = r;
      repDir = x < 208 ? -1 : 1;
      repCount = 0;
      repAt = now + 450;
      pressUsed = true;
      step(r, repDir, 0, now);
      return;
    }
}

bool pageTyping() { return page == PG_NAME || page == PG_WRITE; }

// A real key becomes a tap on the matching on-screen key, so both follow the same rules.
void pageKey(char ch, uint32_t now) {
  if (!pageTyping()) return;
  const bool note = page == PG_WRITE;
  int x = -1, y = 132;
  if (isalpha((unsigned char)ch)) {
    const char up = (char)toupper((unsigned char)ch);
    static const int X0[3] = {1, 17, 48};
    for (int row = 0; row < 3 && x < 0; row++) {
      const char *at = strchr(KEY_ROWS[row], up);
      if (at) x = X0[row] + (int)(at - KEY_ROWS[row]) * 32 + 15, y = 45 + row * 29;
    }
    shiftOn = ch == up;
  } else if (ch == '\b') x = 285, y = 103;
  else if (ch == 27) x = 20;
  else if (ch == ' ') x = note ? 213 : 160;
  else if (ch == '\n') x = 285;
  else if (note && ch == '.') x = 93;
  else if (note && ch == '?') x = 126;
  else if (note && ch == '!') x = 160;
  if (x < 0) return;
  keyTap(x, y, now);
  topDirty = true;
}

void pageRelease(int x, int y, uint32_t heldMs, uint32_t now) {
  repRow = -1;
  if (pressUsed) return;
  if (heldMs < 800) tap(x, y, now);
  topDirty = true;
}
