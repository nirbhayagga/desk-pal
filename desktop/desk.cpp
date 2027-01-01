// Desk Pal for the computer: the board's firmware (setup() and loop() from main.cpp) running in a
// window, with the mouse as the finger. Windows, macOS and Linux, and the browser (Emscripten).
//
//   desk-pal                      the window
//   desk-pal --walk               and the pal out on the desktop
//   desk-pal --headless SCRIPT    no window: runs a script and saves screenshots (docs/media)
//   desk-pal --settings FILE      keep the settings in FILE instead of the usual place
//
// What's added around the firmware: a window that's just the screen, with a small bar over it while
// the mouse is there; the pal out on the desktop (roam.cpp); desktop notifications and a chime for
// letters and messages; a tray menu; and the settings page opened in the browser.
#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#elif defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif
#define SDL_MAIN_USE_CALLBACKS 1
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <zlib.h>
#include <atomic>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#define DESK_SHIM_IMPL  // the desk_*() time functions by name (shim/force.h), without its macros
#include "shim/force.h"
#include <Preferences.h>
#include <TFT_eSPI.h>
#include <WebServer.h>
#include "host.h"
#include "house.h"
#include "letters.h"
#include "ota.h"
#include "pages.h"
#include "proc.h"
#include "roam.h"
#include "settings.h"
#include "skins.h"
#include "talk.h"
#include "mate.h"
#include "pet.h"
#include "text.h"
#include "zones_data.h"

extern TFT_eSPI tft;  // main.cpp
void setup();
void loop();

bool windowPng(SDL_Renderer *r, const std::string &path);  // roam.cpp has a use for it too

void netbgDeskSync();  // netbg_desk.cpp

namespace {

constexpr int SW = 320, SH = 240;            // the screen
constexpr int EDGE = 3;                      // the rim around it
#if defined(__EMSCRIPTEN__)
constexpr int BAR = 0;
#else
constexpr int BAR = 18;                      // above it: see-through, until the mouse comes
#endif
constexpr int LW = SW + 2 * EDGE, LH = BAR + SH + 2 * EDGE;
struct Box {
  int x, y, w, h;
  bool in(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
};
constexpr Box SCREEN{EDGE, BAR + EDGE, SW, SH};

// ---- the app's state ----

bool headless = false, walkArg = false;
std::string settingsArg, scriptArg, exePath;
int argc0;
char **argv0;
uint64_t virtualMs = 0;

std::mutex serialMu;
std::deque<char> serialIn;
bool touching = false, bootKey = false;
int touchX = 0, touchY = 0, backlightLevel = 255;
bool led[3] = {true, true, true};  // the pins' levels: the LED is lit by a low one

SDL_Window *win = nullptr;
SDL_Renderer *ren = nullptr;
SDL_Texture *tex = nullptr;
SDL_AudioStream *audio = nullptr;
uint64_t lastPresent = 0;
bool help = false, quitting = false;
bool started = false;  // the settings are loaded, so there's something to save
std::string shotNext;  // console "desk shot": saved with the next frame
std::string toast;
uint64_t toastUntil = 0;

struct DeskPrefs {
  int scale = 2;
  bool top = false, walk = false, sound = true;
  int x = 0, y = 0;
  bool placed = false;  // x and y mean something
  int palSize = 0;      // roam.h; 0: to fit the screen
  int palsOut = 3;      // how many go out on the desktop together: the pal, and the ones it lives with
  bool hinted = false;  // it said what it can do out there
  int letter = -1;  // the newest letter it told her about
} dp;

void loadDeskPrefs() {
  Preferences p;
  p.begin("desk", true);
  dp.scale = SDL_clamp(p.getInt("scale", 2), 1, 4);
  dp.top = p.getBool("top", false);
  dp.walk = p.getBool("walk", false);
  dp.sound = p.getBool("sound", true);
  dp.placed = p.isKey("x") && p.isKey("y");
  dp.x = p.getInt("x", 0);
  dp.y = p.getInt("y", 0);
  dp.palSize = p.getInt("palSize", 0);
  dp.palsOut = constrain(p.getInt("palsOut", 3), 1, roam::MAX);
  dp.hinted = p.getBool("hinted", false);
  dp.letter = p.getInt("letter", -1);
  p.end();
}

void saveDeskPrefs() {
  if (win && !headless) {
    int x, y;
    if (SDL_GetWindowPosition(win, &x, &y)) dp.x = x, dp.y = y, dp.placed = true;
  }
  Preferences p;
  p.begin("desk", false);
  p.putInt("scale", dp.scale);
  p.putBool("top", dp.top);
  p.putBool("walk", dp.walk);
  p.putBool("sound", dp.sound);
  if (dp.placed) {
    p.putInt("x", dp.x);
    p.putInt("y", dp.y);
  }
  p.putInt("palSize", dp.palSize);
  p.putInt("palsOut", dp.palsOut);
  p.putBool("hinted", dp.hinted);
  p.putInt("letter", dp.letter);
  p.end();
}

void say(const char *s, uint32_t ms = 2500) {
  toast = s;
  toastUntil = SDL_GetTicks() + ms;
}

// ---- first start: the computer's time zone, and a touch calibration for the mouse ----

const char *zonePosix(const std::string &name) {
  for (const auto &z : DESK_ZONES)
    if (name == z[0]) return z[1];
  return nullptr;
}

#if defined(__EMSCRIPTEN__)
EM_JS(char *, jsZoneName, (), {
  var z = "";
  try { z = Intl.DateTimeFormat().resolvedOptions().timeZone || ""; } catch (e) {}
  return stringToNewUTF8(z);
});
#endif

// Fills name ("America/Los_Angeles", or "" if it can't tell) and posix ("PST8PDT,M3.2.0,M11.1.0").
bool computerZone(std::string &name, std::string &posix) {
#if defined(__EMSCRIPTEN__)
  char *z = jsZoneName();
  name = z;
  free(z);
#elif defined(_WIN32)
  DYNAMIC_TIME_ZONE_INFORMATION tz{};
  if (GetDynamicTimeZoneInformation(&tz) == TIME_ZONE_ID_INVALID) return false;
  // POSIX counts hours west of UTC, as Windows' bias does (in minutes).
  auto off = [](long west) {
    char b[24];
    const long a = west < 0 ? -west : west;
    if (a % 60) snprintf(b, sizeof b, "%s%ld:%02ld", west < 0 ? "-" : "", a / 60, a % 60);
    else snprintf(b, sizeof b, "%ld", west / 60);
    return std::string(b);
  };
  auto label = [](long west) {  // <-08>, <+0530>
    char b[16];
    const long east = -west, a = east < 0 ? -east : east;
    if (a % 60) snprintf(b, sizeof b, "<%c%02ld%02ld>", east < 0 ? '-' : '+', a / 60, a % 60);
    else snprintf(b, sizeof b, "<%c%02ld>", east < 0 ? '-' : '+', a / 60);
    return std::string(b);
  };
  const long stdWest = tz.Bias + tz.StandardBias, dstWest = tz.Bias + tz.DaylightBias;
  posix = label(stdWest) + off(stdWest);
  if (tz.DaylightDate.wMonth && !tz.DynamicDaylightTimeDisabled) {
    char r[64];
    snprintf(r, sizeof r, ",M%d.%d.%d/%d,M%d.%d.%d/%d", tz.DaylightDate.wMonth, tz.DaylightDate.wDay, tz.DaylightDate.wDayOfWeek,
             tz.DaylightDate.wHour, tz.StandardDate.wMonth, tz.StandardDate.wDay, tz.StandardDate.wDayOfWeek, tz.StandardDate.wHour);
    posix += label(dstWest) + off(dstWest) + r;
  }
  return true;
#else
  const char *env = getenv("TZ");
  if (env && *env) {
    name = env[0] == ':' ? env + 1 : env;
    if (!zonePosix(name) && !strchr(env, '/')) {  // already POSIX
      posix = env;
      name.clear();
      return true;
    }
  } else {
    char link[512];
    const ssize_t n = readlink("/etc/localtime", link, sizeof link - 1);
    if (n > 0) {
      link[n] = 0;
      const char *z = strstr(link, "zoneinfo/");
      if (z) name = z + 9;
    }
  }
#endif
  if (const char *p = zonePosix(name)) {
    posix = p;
    return true;
  }
  name.clear();
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
  // The zone file's last line is its POSIX form (TZif version 2 and later).
  FILE *f = fopen("/etc/localtime", "rb");
  if (!f) return false;
  std::string all;
  char buf[4096];
  size_t got;
  while ((got = fread(buf, 1, sizeof buf, f)) > 0) all.append(buf, got);
  fclose(f);
  while (!all.empty() && all.back() == '\n') all.pop_back();
  const size_t nl = all.rfind('\n');
  if (nl == std::string::npos || all.compare(0, 4, "TZif")) return false;
  posix = all.substr(nl + 1);
  return !posix.empty() && posix.size() < 64;
#else
  return false;
#endif
}

void firstStart() {
  Preferences p;
  p.begin("touch", false);
  if (!p.isKey("xMin")) {  // raw readings are the pixel times ten (shim.cpp)
    p.putInt("xMin", 0);
    p.putInt("xMax", SW * 10);
    p.putInt("yMin", 0);
    p.putInt("yMax", SH * 10);
  }
  p.end();
  p.begin("cfg", false);
  if (!p.isKey("tz")) {
    std::string name, posix;
    if (computerZone(name, posix)) {
      p.putString("tz", posix.c_str());
      p.putString("tzName", name.c_str());
    }
  }
  p.end();
}

// ---- pictures ----

void rgb888(const uint16_t *src, int w, int h, int zoom, std::vector<uint8_t> &out) {
  out.resize((size_t)w * zoom * h * zoom * 3);
  uint8_t *o = out.data();
  for (int y = 0; y < h * zoom; y++)
    for (int x = 0; x < w * zoom; x++) {
      const uint16_t c = src[(y / zoom) * w + x / zoom];
      *o++ = (uint8_t)(((c >> 11) & 31) * 255 / 31);
      *o++ = (uint8_t)(((c >> 5) & 63) * 255 / 63);
      *o++ = (uint8_t)((c & 31) * 255 / 31);
    }
}

bool writePng(const std::string &path, const uint8_t *px, int w, int h, int channels) {
  std::vector<uint8_t> raw;
  raw.reserve((size_t)(w * channels + 1) * h);
  for (int y = 0; y < h; y++) {
    raw.push_back(0);
    raw.insert(raw.end(), px + (size_t)y * w * channels, px + (size_t)(y + 1) * w * channels);
  }
  uLongf zlen = compressBound((uLong)raw.size());
  std::vector<uint8_t> z(zlen);
  if (compress2(z.data(), &zlen, raw.data(), (uLong)raw.size(), 9) != Z_OK) return false;
  FILE *f = fopen(path.c_str(), "wb");
  if (!f) return false;
  auto be = [](uint8_t *b, uint32_t v) { b[0] = v >> 24, b[1] = v >> 16, b[2] = v >> 8, b[3] = v; };
  auto chunk = [&](const char *type, const uint8_t *data, uint32_t len) {
    uint8_t b[4];
    be(b, len);
    fwrite(b, 1, 4, f);
    fwrite(type, 1, 4, f);
    if (len) fwrite(data, 1, len, f);
    uLong crc = crc32(0, (const Bytef *)type, 4);
    if (len) crc = crc32(crc, data, len);
    be(b, (uint32_t)crc);
    fwrite(b, 1, 4, f);
  };
  fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
  uint8_t ihdr[13];
  be(ihdr, w);
  be(ihdr + 4, h);
  ihdr[8] = 8;
  ihdr[9] = channels == 4 ? 6 : 2;
  ihdr[10] = ihdr[11] = ihdr[12] = 0;
  chunk("IHDR", ihdr, 13);
  chunk("IDAT", z.data(), (uint32_t)zlen);
  chunk("IEND", nullptr, 0);
  return fclose(f) == 0;
}

bool screenPng(const std::string &path, int zoom) {
  std::vector<uint8_t> px;
  rgb888(tft.screen(), SW, SH, zoom, px);
  return writePng(path, px.data(), SW * zoom, SH * zoom, 3);
}

// ---- sound: a short chime, made on the spot ----

void chime(int kind) {
  if (!audio || !dp.sound) return;
  const int rate = 48000;
  // kind 0: two notes up (a letter or a message); 1: one soft note (a heart went out)
  const float notes0[] = {784.0f, 1175.0f}, notes1[] = {1047.0f};
  const float *notes = kind == 0 ? notes0 : notes1;
  const int count = kind == 0 ? 2 : 1;
  const int step = rate * 12 / 100, len = rate * 6 / 10;
  std::vector<float> s((size_t)(step * (count - 1) + len), 0.0f);
  for (int k = 0; k < count; k++)
    for (int i = 0; i < len; i++) {
      const float t = (float)i / rate, env = SDL_expf(-t * 7.0f) * SDL_min(1.0f, t * 400.0f);
      s[(size_t)(k * step + i)] += 0.18f * env * (SDL_sinf(2 * SDL_PI_F * notes[k] * t) + 0.25f * SDL_sinf(4 * SDL_PI_F * notes[k] * t));
    }
  SDL_PutAudioStreamData(audio, s.data(), (int)(s.size() * sizeof(float)));
}

// ---- notifications ----

std::string psQuote(const std::string &s) {  // a PowerShell single-quoted string
  std::string q = "'";
  for (char c : s) q += c == '\'' ? std::string("''") : std::string(1, c);
  return q + "'";
}

std::string base64(const std::string &in) {
  static const char *T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string o;
  size_t i = 0;
  for (; i + 2 < in.size(); i += 3) {
    const uint32_t v = (uint8_t)in[i] << 16 | (uint8_t)in[i + 1] << 8 | (uint8_t)in[i + 2];
    o += T[v >> 18], o += T[v >> 12 & 63], o += T[v >> 6 & 63], o += T[v & 63];
  }
  if (i + 1 == in.size()) {
    const uint32_t v = (uint8_t)in[i] << 16;
    o += T[v >> 18], o += T[v >> 12 & 63], o += "==";
  } else if (i + 2 == in.size()) {
    const uint32_t v = (uint8_t)in[i] << 16 | (uint8_t)in[i + 1] << 8;
    o += T[v >> 18], o += T[v >> 12 & 63], o += T[v >> 6 & 63], o += '=';
  }
  return o;
}

#if defined(__EMSCRIPTEN__)
EM_JS(void, jsNotify, (const char *t, const char *b), {
  try {
    if (window.Notification && Notification.permission === "granted") new Notification(UTF8ToString(t), {body: UTF8ToString(b)});
  } catch (e) {}
});
#endif

void desktopNotify(const std::string &title, const std::string &text) {
  if (headless) return;
#if defined(__EMSCRIPTEN__)
  jsNotify(title.c_str(), text.c_str());
#else
  std::thread([title, text] {
    std::string out;
#if defined(_WIN32)
    // A balloon from a tray icon; Windows 10 and 11 show it as a regular notification.
    const std::string ps = "Add-Type -AssemblyName System.Windows.Forms; $n = New-Object System.Windows.Forms.NotifyIcon; "
                           "$n.Icon = [System.Drawing.SystemIcons]::Information; $n.Visible = $true; $n.ShowBalloonTip(8000, " +
                           psQuote(title) + ", " + psQuote(text.empty() ? " " : text) + ", 'None'); Start-Sleep -Seconds 9; $n.Dispose()";
    std::string utf16;  // -EncodedCommand takes UTF-16LE, base64
    const int n = MultiByteToWideChar(CP_UTF8, 0, ps.c_str(), (int)ps.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, ps.c_str(), (int)ps.size(), &w[0], n);
    for (wchar_t c : w) utf16 += (char)(c & 0xFF), utf16 += (char)(c >> 8);
    proc::run({"powershell", "-NoProfile", "-NonInteractive", "-WindowStyle", "Hidden", "-EncodedCommand", base64(utf16)}, out);
#elif defined(__APPLE__)
    proc::run({"osascript", "-e", "on run argv", "-e", "display notification (item 2 of argv) with title (item 1 of argv)", "-e",
               "end run", title, text},
              out);
#else
    proc::run({"notify-send", "-a", "Desk Pal", title, text}, out);
#endif
  }).detach();
#endif
}

bool windowInFront() {
  if (!win) return false;
  const SDL_WindowFlags f = SDL_GetWindowFlags(win);
  return (f & SDL_WINDOW_INPUT_FOCUS) && !(f & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED));
}

// A letter that arrived today: the clock shows it, and the computer says so once.
void checkLetters() {
  static uint64_t next = 0;
  if (SDL_GetTicks() < next) return;
  next = SDL_GetTicks() + 20000;
  tm t;
  if (!getLocalTime(&t, 0)) return;
  const int w = letters::waiting(t, cfg.wake);
  if (w < 0 || w == dp.letter) return;
  dp.letter = w;
  saveDeskPrefs();
  char title[96];
  toUtf8(letters::title(w), title, sizeof title);
  chime(0);
  if (!windowInFront()) desktopNotify("A letter came", title);
}

// ---- the window ----

int cornerIn(int r, int row) {  // how far in a rounded corner starts
  const float d = r - row - 0.5f;
  return (int)SDL_ceilf(r - SDL_sqrtf((float)r * r - d * d));
}

void fillRound(int x, int y, int w, int h, int r) {
  for (int i = 0; i < r; i++) {  // rows of the rounded corners
    const int in = cornerIn(r, i);
    SDL_FRect a{(float)(x + in), (float)(y + i), (float)(w - 2 * in), 1}, b{(float)(x + in), (float)(y + h - 1 - i), (float)(w - 2 * in), 1};
    SDL_RenderFillRect(ren, &a);
    SDL_RenderFillRect(ren, &b);
  }
  SDL_FRect m{(float)x, (float)(y + r), (float)w, (float)(h - 2 * r)};
  SDL_RenderFillRect(ren, &m);
}

void color(uint32_t rgb, uint8_t a = 255) { SDL_SetRenderDrawColor(ren, rgb >> 16, rgb >> 8 & 255, rgb & 255, a); }

const char *HELP[] = {
    "Desk Pal",
    "",
    "Mouse      touch the screen",
    "B (hold)   the BOOT button",
    "W          the pal on your desktop",
    "T          always on top",
    "M          sounds on or off",
    "S          save a screenshot",
    ",          settings (in the browser)",
    "1 to 4     window size",
    "H          close this",
};

// The bar over the screen: drag it to move the window; its buttons are at the right.
enum Btn { B_PAL, B_SIZE, B_TOP, B_SETTINGS, B_HELP, B_CLOSE, B_COUNT };
constexpr int BTN_W = 17;
const uint8_t BTN_PX[B_COUNT][7] = {
    {0b0011100, 0b0011100, 0b0001000, 0b0111110, 0b0001000, 0b0010100, 0b0100010},  // someone walking out
    {0b1111000, 0b1001000, 0b1001111, 0b1111001, 0b0001001, 0b0001001, 0b0001111},
    {0b0011100, 0b0011100, 0b0011100, 0b0111110, 0b0001000, 0b0001000, 0b0001000},  // a pin
    {0b0001000, 0b0111110, 0b0110110, 0b1100011, 0b0110110, 0b0111110, 0b0001000},
    {0b0011100, 0b0100010, 0b0000010, 0b0001100, 0b0001000, 0b0000000, 0b0001000},
    {0b1000001, 0b0100010, 0b0010100, 0b0001000, 0b0010100, 0b0100010, 0b1000001},
};
float mouseX = -1, mouseY = -1;  // over the window, in its own pixels
uint64_t barUntil = 0;
int downOn = -1;                 // the button the mouse went down on
bool moving = false;             // the window is being dragged
float grabX = 0, grabY = 0;
int grabWX = 0, grabWY = 0;

Box btnBox(int b) { return {LW - 6 - (B_COUNT - b) * BTN_W, 0, BTN_W, BAR}; }

int btnAt(float x, float y) {
  for (int b = 0; BAR && b < B_COUNT; b++)
    if (btnBox(b).in(x, y)) return b;
  return -1;
}

bool letterHome = false;         // the pal came in from the desktop to bring a letter, and goes out again when that's read
bool needsPal() { return letterHome || page == PG_LETTER || page == PG_TOUR; }  // it stays in for that
bool palStays() { return dp.walk && (roam::on() || needsPal()); }  // there's something to see without the clock

const char *btnName(int b) {
  switch (b) {
    case B_PAL: return dp.walk ? "Call the pal back in" : "The pal on your desktop";
    case B_SIZE: return "Bigger or smaller";
    case B_TOP: return dp.top ? "On top: let go" : "Keep it on top";
    case B_SETTINGS: return "Settings";
    case B_HELP: return "Help";
    case B_CLOSE: return palStays() ? "Close (the pal stays)" : "Quit";
    default: return "desk pal";
  }
}

bool toasting() { return !toast.empty() && SDL_GetTicks() < toastUntil; }

bool barShown() {
  if (!BAR) return false;
  const uint64_t now = SDL_GetTicks();
  if (moving || (SDL_GetMouseFocus() == win && mouseX >= 0)) barUntil = now + 500;
  return now < barUntil || toasting();
}

// Clicks go to what's behind where nothing is drawn.
void shapeWindow(bool bar) {
#if !defined(__EMSCRIPTEN__)
  static int was = -1;
  int w, h;
  SDL_GetWindowSize(win, &w, &h);
  const int key = w * 2 + bar;
  if (key == was || h <= 0) return;
  was = key;
  SDL_Surface *s = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_RGBA32);
  if (!s) return;
  const int top = bar ? 0 : BAR, round = bar ? 7 : 8;
  for (int y = top; y < LH; y++) {  // with the corners cut, where see-through doesn't work
    const int in = SDL_max(y < top + round ? cornerIn(round, y - top) : 0, y >= LH - 8 ? cornerIn(8, LH - 1 - y) : 0);
    const SDL_Rect r{in * w / LW, y * h / LH, w - 2 * in * w / LW, (y + 1) * h / LH - y * h / LH};
    SDL_FillSurfaceRect(s, &r, SDL_MapSurfaceRGBA(s, 255, 255, 255, 255));
  }
  SDL_SetWindowShape(win, s);
  SDL_DestroySurface(s);
  roam::clockTop = h * BAR / LH;
#endif
}

bool redraw = true;  // the window needs it, whether or not anything changed

void present() {
  if (!ren) return;
  lastPresent = SDL_GetTicks();
  if (SDL_GetWindowFlags(win) & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED)) return;
  const bool bar = barShown();
  const int over = bar && SDL_GetMouseFocus() == win ? btnAt(mouseX, mouseY) : -1, lit = backlightLevel <= 0 ? 0 : 70 + backlightLevel * 185 / 255;
  static std::vector<uint16_t> shown((size_t)SW * SH);
  static std::string shownKey;
  char key[64];
  snprintf(key, sizeof key, "%d %d %d %d%d%d %d%d%d%d %d|", bar, over, lit, led[0], led[1], led[2], help, dp.walk, palStays(), dp.top, dp.scale);
  const std::string k = std::string(key) + (toasting() ? toast : "");
  if (!redraw && shotNext.empty() && k == shownKey && !memcmp(shown.data(), tft.screen(), shown.size() * 2)) return;
  redraw = false;
  shownKey = k;
  memcpy(shown.data(), tft.screen(), shown.size() * 2);
  SDL_UpdateTexture(tex, nullptr, tft.screen(), SW * 2);
  SDL_SetTextureColorMod(tex, lit, lit, lit);
  SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);
  SDL_SetRenderDrawColor(ren, 0, 0, 0, 0);
  SDL_RenderClear(ren);
  shapeWindow(bar);
  if (bar) {
    color(0x2b2735);
    fillRound(0, 0, LW, BAR + 10, 7);
    for (int b = 0; b < B_COUNT; b++) {
      const Box q = btnBox(b);
      const bool lit = (b == B_PAL && dp.walk) || (b == B_TOP && dp.top);
      if (b == over) {
        color(b == B_CLOSE ? 0x9c3348 : 0x4a4459);
        fillRound(q.x + 1, 2, q.w - 2, BAR - 4, 3);
      }
      color(lit ? 0xff8fb8 : b == over ? 0xffffff : 0xa59bc0);
      for (int y = 0; y < 7; y++)
        for (int x = 0; x < 7; x++)
          if (BTN_PX[b][y] >> (6 - x) & 1) {
            const SDL_FRect d{(float)(q.x + (BTN_W - 7) / 2 + x), (float)(5 + y), 1, 1};
            SDL_RenderFillRect(ren, &d);
          }
    }
    color(over >= 0 ? 0xe8e4f0 : 0xa59bc0);
    SDL_RenderDebugText(ren, 9, 5, over < 0 && toasting() ? toast.c_str() : btnName(over));
  }
  // The rim: the board's RGB light shows in it.
  const bool r = !led[0], g = !led[1], b = !led[2];
  color(r || g || b ? (r ? 0xff3040 : 0) | (g ? 0x30ff60 : 0) | (b ? 0x4080ff : 0) : 0x16141b);
  fillRound(0, BAR, LW, LH - BAR, 8);
  const SDL_FRect dst{(float)SCREEN.x, (float)SCREEN.y, SW, SH};
  SDL_RenderTexture(ren, tex, nullptr, &dst);
  static const int CORNER[5] = {5, 3, 2, 1, 1};  // the screen's own corners, rounded to match
  for (int i = 0; i < 5; i++)
    for (int k = 0; k < 4; k++) {
      const SDL_FRect c{(float)(k & 1 ? SCREEN.x + SW - CORNER[i] : SCREEN.x), (float)(k & 2 ? SCREEN.y + SH - 1 - i : SCREEN.y + i), (float)CORNER[i], 1};
      SDL_RenderFillRect(ren, &c);
    }
  if (!BAR && toasting()) {
    color(0x2b2735);
    const SDL_FRect f{(float)SCREEN.x, (float)SCREEN.y, SW, 14};
    SDL_RenderFillRect(ren, &f);
    color(0xe8e4f0);
    SDL_RenderDebugText(ren, SCREEN.x + 6, SCREEN.y + 3, toast.c_str());
  }
  if (help) {
    color(0x000000, 215);
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    SDL_RenderFillRect(ren, &dst);
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);
    for (int i = 0; i < (int)SDL_arraysize(HELP); i++) {
      color(i == 0 ? 0xffd34d : 0xe8e4f0);
      SDL_RenderDebugText(ren, SCREEN.x + 16, SCREEN.y + 22 + i * 16, HELP[i]);
    }
  }
  if (!shotNext.empty()) {
    printf("desk: %s\n", windowPng(ren, shotNext) ? "saved" : SDL_GetError());
    fflush(stdout);
    shotNext.clear();
  }
  SDL_RenderPresent(ren);
}

void setScale(int s) {
  dp.scale = SDL_clamp(s, 1, 4);
  if (win) SDL_SetWindowSize(win, LW * dp.scale, LH * dp.scale);
}

void setTop(bool on) {
  dp.top = on;
  if (win) SDL_SetWindowAlwaysOnTop(win, on);
}

void openSettings() {
  if (page == PG_PHONE) {  // already up: the browser again
    if (*deskSettingsUrl()) host::openUrl(deskSettingsUrl());
    return;
  }
  if (page != PG_NONE) pageClose();
  pageOpen(PG_PHONE, millis());
}

void saveShot() {
  const char *dir = SDL_GetUserFolder(SDL_FOLDER_PICTURES);
  std::string base = dir ? dir : "";
  tm t;
  const time_t now = desk_time(nullptr);
  desk_localtime_r(&now, &t);
  char name[64];
  strftime(name, sizeof name, "desk-pal-%Y%m%d-%H%M%S.png", &t);
  if (screenPng(base + name, 2)) say("Saved to Pictures");
  else say("Couldn't save it");
}

// ---- the pal on the desktop (roam.cpp) ----

bool nightNow() {
  tm t;
  return getLocalTime(&t, 0) && inNight(t.tm_hour * 60 + t.tm_min);
}

bool letterWaiting() {
  tm t;
  return getLocalTime(&t, 0) && letters::waiting(t, cfg.wake) >= 0;
}

void showClock() {
  SDL_ShowWindow(win);
  SDL_RaiseWindow(win);
}

void setWalk(bool on) {
#if defined(__EMSCRIPTEN__)
  return say("Only in the app");
#endif
  dp.walk = on;
  letterHome = false;
  if (on && petAway() && !house::palIsOut()) say("It's on another screen");
  else say(on ? "Out for a walk" : "Back home");
  if (!on && !(SDL_GetWindowFlags(win) & SDL_WINDOW_MINIMIZED)) SDL_ShowWindow(win);  // or there'd be nothing left to see
  saveDeskPrefs();
}

// The pal is in its room, out here, or on another screen of the house. Out here, the ones it lives
// with can come along.
void palUpdate(uint64_t now, float dt) {
  mateSetOut(dp.palsOut - 1);
  const bool letter = letterWaiting();
  if (house::palCalledIn()) dp.walk = false, saveDeskPrefs();  // she tapped its room
  if (!letter || nightNow()) letterHome = false;
  if (dp.walk && (!needsPal() || (roam::on() && page == PG_LETTER))) {  // out already: she's reading an old letter
    if (!roam::on() && (house::palIsOut() || house::palGoOut(millis()))) {
      if (!roam::start(win, dp.palSize)) {
        house::palComeIn();
        dp.walk = false;
        say("Can't walk here");
      } else if (!dp.hinted) {
        dp.hinted = true;
        roam::say("Click me, or pick me up! Two clicks: the clock", 9000, 1800);
      }
    }
  } else {
    house::palComeIn();
  }
  if (roam::on() && !house::palIsOut()) roam::stop();
  roam::update(now, dt, nightNow(), letter);
}

void palEvent(roam::Did d) {
  switch (d) {
    case roam::PETTED:
      if (letterWaiting() && !nightNow()) {  // it has something for her
        letterHome = true;
        showClock();
      } else if (cfg.talk && SDL_rand(3) == 0) {
        roam::say(talkLine(TK_PETTED), 3500, 0);
      }
      break;
    case roam::OPEN: showClock(); break;
    case roam::GO_HOME: setWalk(false); break;
    case roam::SIZED: dp.palSize = roam::size(); break;
    default: break;
  }
}

// ---- the tray menu ----

SDL_Tray *tray = nullptr;
SDL_TrayMenu *trayMenu = nullptr;
SDL_TrayEntry *trayWalk = nullptr, *trayTop = nullptr, *traySound = nullptr, *trayNew = nullptr, *trayPals = nullptr;
std::string trayNewFor;  // the version trayNew is about
enum TrayAction { TRAY_NONE, TRAY_SHOW, TRAY_WALK, TRAY_PALS, TRAY_TOP, TRAY_SOUND, TRAY_SETTINGS, TRAY_NEW, TRAY_QUIT };
std::atomic<int> trayAction{TRAY_NONE};

void SDLCALL onTray(void *what, SDL_TrayEntry *) { trayAction = (int)(intptr_t)what; }

// How many go out on the desktop together. The ones the pal lives with (the phone page) come along.
const char *palsLabel() {
  static const char *const L[] = {"Out on the desktop: one pal", "Out on the desktop: up to two pals", "Out on the desktop: up to three pals"};
  return L[constrain(dp.palsOut, 1, 3) - 1];
}

void morePals() {  // one, two, three, and round again
  dp.palsOut = dp.palsOut % roam::MAX + 1;
  saveDeskPrefs();
  say(dp.palsOut == 1 ? "One pal goes out" : dp.palsOut == 2 ? "Two who live together go out" : "All who live together go out");
}

SDL_Surface *palIcon(int size) {
  const int bw = skinW(), bh = skinH(), side = SDL_max(bw, bh);
  std::vector<uint16_t> a((size_t)side * side, 0x0000), b((size_t)side * side, 0xFFFF);
  skinDraw(petSkin(), ACT_IDLE, 0, false, a.data(), side, side, (side - bw) / 2, side - bh);
  skinDraw(petSkin(), ACT_IDLE, 0, false, b.data(), side, side, (side - bw) / 2, side - bh);
  SDL_Surface *s = SDL_CreateSurface(side, side, SDL_PIXELFORMAT_RGBA32);
  if (!s) return nullptr;
  for (int i = 0; i < side * side; i++) {
    uint8_t *o = (uint8_t *)s->pixels + (i / side) * s->pitch + (i % side) * 4;
    if (a[i] == 0x0000 && b[i] == 0xFFFF) {
      o[0] = o[1] = o[2] = o[3] = 0;
      continue;
    }
    const uint16_t c = (uint16_t)((a[i] >> 8) | (a[i] << 8));
    o[0] = (uint8_t)(((c >> 11) & 31) * 255 / 31), o[1] = (uint8_t)(((c >> 5) & 63) * 255 / 63), o[2] = (uint8_t)((c & 31) * 255 / 31);
    o[3] = 255;
  }
  SDL_Surface *out = SDL_ScaleSurface(s, size, size, SDL_SCALEMODE_NEAREST);
  SDL_DestroySurface(s);
  return out;
}

void trayStart() {
#if !defined(__EMSCRIPTEN__)
  SDL_Surface *icon = palIcon(32);
  tray = SDL_CreateTray(icon, "Desk Pal");
  if (icon) {
    SDL_SetWindowIcon(win, icon);
    SDL_DestroySurface(icon);
  }
  if (!tray) return;
  SDL_TrayMenu *m = trayMenu = SDL_CreateTrayMenu(tray);
  auto add = [&](const char *label, SDL_TrayEntryFlags f, TrayAction a) {
    SDL_TrayEntry *e = SDL_InsertTrayEntryAt(m, -1, label, f);
    if (e) SDL_SetTrayEntryCallback(e, onTray, (void *)(intptr_t)a);
    return e;
  };
  add("Show the clock", SDL_TRAYENTRY_BUTTON, TRAY_SHOW);
  trayWalk = add("The pal on the desktop", SDL_TRAYENTRY_CHECKBOX | (dp.walk ? SDL_TRAYENTRY_CHECKED : 0), TRAY_WALK);
  trayPals = add(palsLabel(), SDL_TRAYENTRY_BUTTON, TRAY_PALS);
  trayTop = add("Always on top", SDL_TRAYENTRY_CHECKBOX | (dp.top ? SDL_TRAYENTRY_CHECKED : 0), TRAY_TOP);
  traySound = add("Sounds", SDL_TRAYENTRY_CHECKBOX | (dp.sound ? SDL_TRAYENTRY_CHECKED : 0), TRAY_SOUND);
  add("Settings...", SDL_TRAYENTRY_BUTTON, TRAY_SETTINGS);
  SDL_InsertTrayEntryAt(m, -1, nullptr, 0);  // a line
  add("Quit", SDL_TRAYENTRY_BUTTON, TRAY_QUIT);
#endif
}

// A new version is out (net_desk.cpp found it): an item at the top of the menu opens its page.
void trayNews() {
  const char *v = ota::newVersion();
  if (!trayMenu || !v[0] || trayNewFor == v) return;
  trayNewFor = v;
  const std::string label = std::string("Desk Pal ") + v + " is out: download it";
  if (trayNew) {
    SDL_SetTrayEntryLabel(trayNew, label.c_str());
    return;
  }
  trayNew = SDL_InsertTrayEntryAt(trayMenu, 0, label.c_str(), SDL_TRAYENTRY_BUTTON);
  if (!trayNew) return;
  SDL_SetTrayEntryCallback(trayNew, onTray, (void *)(intptr_t)TRAY_NEW);
  SDL_InsertTrayEntryAt(trayMenu, 1, nullptr, 0);  // a line under it
}

void traySync() {
  trayNews();
  if (trayWalk) SDL_SetTrayEntryChecked(trayWalk, dp.walk);
  if (trayPals) SDL_SetTrayEntryLabel(trayPals, palsLabel());
  if (trayTop) SDL_SetTrayEntryChecked(trayTop, dp.top);
  if (traySound) SDL_SetTrayEntryChecked(traySound, dp.sound);
}

void toggleSound() {
  dp.sound = !dp.sound;
  say(dp.sound ? "Sounds on" : "Sounds off");
  saveDeskPrefs();
}

// ---- headless runs ----

// A real key, while the on-screen keyboard is open (pages.h).
void typeKey(SDL_Keycode k, SDL_Keymod mod, bool repeat) {
  const bool shift = (mod & SDL_KMOD_SHIFT) != 0, caps = (mod & SDL_KMOD_CAPS) != 0;
  char ch = 0;
  if (k >= SDLK_A && k <= SDLK_Z) ch = (char)((shift != caps ? 'A' : 'a') + (k - SDLK_A));
  else if (k == SDLK_SPACE) ch = ' ';
  else if (k == SDLK_BACKSPACE) ch = '\b';
  else if (k == SDLK_RETURN || k == SDLK_KP_ENTER) ch = repeat ? 0 : '\n';
  else if (k == SDLK_ESCAPE) ch = 27;
  else if (k == SDLK_PERIOD || k == SDLK_KP_PERIOD) ch = '.';
  else if (k == SDLK_QUESTION || (k == SDLK_SLASH && shift)) ch = '?';
  else if (k == SDLK_EXCLAIM || (k == SDLK_1 && shift)) ch = '!';
  if (ch) pageKey(ch, millis());
}


void runLoopFor(uint64_t ms) {
  const uint64_t end = virtualMs + ms;
  while (virtualMs < end) {
    loop();
    ::netbgDeskSync();  // as the windowed loop does, so a script can set a server and send to it
    if (virtualMs < end) virtualMs += 1;  // loop() delays 2 ms itself; never stand still
  }
}

void runPaced(uint64_t ms, int speed) {  // against the real clock, so two copies can talk (src/house.h)
  const uint64_t from = virtualMs, t0 = SDL_GetTicks();
  while (virtualMs - from < ms) {
    runLoopFor(10);
    while ((SDL_GetTicks() - t0) * speed < virtualMs - from) SDL_Delay(1);
  }
}

void feed(const std::string &line) {
  std::lock_guard<std::mutex> l(serialMu);
  for (char c : line) serialIn.push_back(c);
  serialIn.push_back('\n');
}

// Each line: a serial command (see main.cpp), or one of these:
//   wait MS                 run for that long
//   real MS [SPEED]         the same at the real clock's pace, or SPEED times that
//   shot FILE [ZOOM]        save the screen as a PNG
//   frames PREFIX N MS [ZOOM]   N screenshots MS apart (PREFIX-000.png ...), for a GIF
//   touch X Y | release     the finger
//   boot down | boot up     the BOOT button
//   key [shift] K           a key on the real keyboard, while the on-screen one is open
int runScript(const char *path) {
  FILE *f = fopen(path, "r");
  if (!f) {
    fprintf(stderr, "can't open %s\n", path);
    return 1;
  }
  char buf[1024];
  int bad = 0;
  while (fgets(buf, sizeof buf, f)) {
    std::string s(buf);
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
    if (s.empty() || s[0] == '#') continue;
    char a[512] = "";
    int n1 = 0, n2 = 0, n3 = 0;
    if (sscanf(s.c_str(), "wait %d", &n1) == 1) runLoopFor((uint64_t)n1);
    else if (sscanf(s.c_str(), "real %d %d", &n1, &n2) >= 1) runPaced((uint64_t)n1, n2 > 0 ? n2 : 1);
    else if (sscanf(s.c_str(), "shot %511s %d", a, &n1) >= 1) {
      if (!screenPng(a, n1 > 0 ? n1 : 1)) fprintf(stderr, "couldn't write %s\n", a), bad++;
    } else if (sscanf(s.c_str(), "frames %511s %d %d %d", a, &n1, &n2, &n3) >= 3) {
      for (int i = 0; i < n1; i++) {
        char name[600];
        snprintf(name, sizeof name, "%s-%03d.png", a, i);
        if (!screenPng(name, n3 > 0 ? n3 : 1)) bad++;
        runLoopFor((uint64_t)n2);
      }
    } else if (sscanf(s.c_str(), "touch %d %d", &n1, &n2) == 2) touching = true, touchX = n1, touchY = n2;
    else if (s == "release") touching = false;
    else if (s.compare(0, 4, "key ") == 0) {  // a real key, or "key shift K"
      const bool shift = s.compare(4, 6, "shift ") == 0;
      typeKey(SDL_GetKeyFromName(s.c_str() + (shift ? 10 : 4)), shift ? SDL_KMOD_LSHIFT : SDL_KMOD_NONE, false);
      runLoopFor(50);
    }
    else if (s == "boot down") bootKey = true;
    else if (s == "boot up") bootKey = false;
    else {
      feed(s);
      runLoopFor(50);
    }
  }
  fclose(f);
  return bad ? 1 : 0;
}

std::deque<std::string> deskCmds;  // console lines for the app itself ("desk shot FILE")

void stdinReader() {  // the console: type serial commands, as on the board's USB port
  char buf[512];
  while (fgets(buf, sizeof buf, stdin)) {
    std::lock_guard<std::mutex> l(serialMu);
    if (!strncmp(buf, "desk ", 5)) {
      std::string c = buf + 5;
      while (!c.empty() && (c.back() == '\n' || c.back() == '\r')) c.pop_back();
      deskCmds.push_back(c);
      continue;
    }
    for (char *c = buf; *c; c++) serialIn.push_back(*c);
  }
}

// "desk shot FILE" (the window), "desk palshot FILE" (the pal on the desktop), "desk pal [drop X Y | up |
// jump | walk X | say WORDS | pet]" (where it is, and making it do something), "desk key K" (press a key: w, t, m, s,
// h, 1 to 4).
void deskCommand(const std::string &c) {
  char a[512] = "";
  if (sscanf(c.c_str(), "shot %511s", a) == 1) shotNext = a;
  else if (sscanf(c.c_str(), "palshot %511s", a) == 1) roam::shot(a);
  else if (c == "pal pet") palEvent(roam::PETTED);
  else if (c.compare(0, 4, "pal ") == 0) roam::command(c.c_str() + 4);
  else if (c == "pal") printf("%s\n", roam::state().c_str());
  else if (sscanf(c.c_str(), "key %511s", a) == 1) {
    SDL_Event e{};
    e.type = SDL_EVENT_KEY_DOWN;
    e.key.key = SDL_GetKeyFromName(a);
    e.key.windowID = SDL_GetWindowID(win);
    SDL_PushEvent(&e);
    e.type = SDL_EVENT_KEY_UP;
    SDL_PushEvent(&e);
  } else printf("desk: shot FILE, palshot FILE, pal [WHAT], key K\n");
  fflush(stdout);
}

}  // namespace

bool windowPng(SDL_Renderer *r, const std::string &path) {
  SDL_Surface *s = r ? SDL_RenderReadPixels(r, nullptr) : nullptr;
  if (!s) return false;
  SDL_Surface *c = SDL_ConvertSurface(s, SDL_PIXELFORMAT_RGBA32);
  SDL_DestroySurface(s);
  if (!c) return false;
  std::vector<uint8_t> px((size_t)c->w * c->h * 4);
  for (int y = 0; y < c->h; y++) memcpy(&px[(size_t)y * c->w * 4], (uint8_t *)c->pixels + y * c->pitch, (size_t)c->w * 4);
  const bool ok = writePng(path, px.data(), c->w, c->h, 4);
  SDL_DestroySurface(c);
  return ok;
}

// ---- what the shims ask of the app (host.h) ----

uint32_t host::nowMs() { return headless ? (uint32_t)virtualMs : (uint32_t)SDL_GetTicks(); }

void host::skip(uint32_t ms) {
  if (headless) {
    virtualMs += ms;
    return;
  }
#if !defined(__EMSCRIPTEN__)  // the browser can't wait inside a frame: delays are skipped
  if (ms >= 20 && SDL_GetTicks() - lastPresent > 16) present();  // what was drawn before a long pause
  SDL_Delay(ms);
#endif
}

bool host::touch(int &x, int &y) {
  if (!touching) return false;
  x = SDL_clamp(touchX, 0, SW - 1);
  y = SDL_clamp(touchY, 0, SH - 1);
  return true;
}

bool host::bootButton() { return bootKey; }
int host::light() { return 0; }  // a bright room: auto brightness stays up
void host::backlight(int level) { backlightLevel = level; }

void host::pinWrite(int pin, int value) {
  if (pin == 4) led[0] = value;
  else if (pin == 16) led[1] = value;
  else if (pin == 17) led[2] = value;
}

void host::restart() {
  saveDeskPrefs();
  prefs::save();
#if defined(__EMSCRIPTEN__)
  EM_ASM(location.reload());
#elif defined(_WIN32)
  wchar_t exe[MAX_PATH];
  GetModuleFileNameW(nullptr, exe, MAX_PATH);
  STARTUPINFOW si{sizeof si};
  PROCESS_INFORMATION pi{};
  if (CreateProcessW(exe, GetCommandLineW(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
  }
  ExitProcess(0);
#else
  SDL_Quit();
  execv(exePath.c_str(), argv0);
  _exit(0);
#endif
}

int host::serialAvailable() {
  std::lock_guard<std::mutex> l(serialMu);
  return (int)serialIn.size();
}

int host::serialRead() {
  std::lock_guard<std::mutex> l(serialMu);
  if (serialIn.empty()) return -1;
  const char c = serialIn.front();
  serialIn.pop_front();
  return (uint8_t)c;
}

void host::serialWrite(const char *s, size_t n) {
  std::lock_guard<std::mutex> l(serialMu);
  fwrite(s, 1, n, stdout);
  if (memchr(s, '\n', n)) fflush(stdout);
}

extern const uint8_t PACK_DATA[];
extern const size_t PACK_SIZE;
const uint8_t *host::pack(size_t &len) {
  len = PACK_SIZE;
  return PACK_DATA;
}

void host::openUrl(const char *url) {
  if (headless) {
    printf("settings page: %s\n", url);
    return;
  }
  SDL_OpenURL(url);
}

std::string host::prefsPath() {
  if (!settingsArg.empty()) return settingsArg;
  if (headless) return "";
#if defined(__EMSCRIPTEN__)
  return "";
#else
  char *dir = SDL_GetPrefPath("Desk Pal", "Desk Pal");
  if (!dir) return "";
  std::string p = std::string(dir) + "settings.bin";
  SDL_free(dir);
  return p;
#endif
}

void host::notify(const char *title, const char *text) {
  chime(0);
  if (!windowInFront()) desktopNotify(title, text);
}

void host::ring() { chime(0); }

void host::palSays(const char *s, uint32_t ms, uint32_t delay) { roam::say(s, ms, delay); }

void host::popup(const char *title, const char *text) { desktopNotify(title, text); }

bool host::isHeadless() { return headless; }

void host::heartSent(bool ok) {
  if (ok) {
    chime(1);
    if (roam::on()) roam::hearts();
  }
}

// One copy at a time for a settings file: a second start shows the first one's clock, and ends.
static std::string besides(const char *ext) {
  const std::string p = host::prefsPath();
  return p.empty() ? "" : p + ext;
}

static bool onlyOne() {
#if !defined(__EMSCRIPTEN__)
  const std::string lock = besides(".lock"), show = besides(".show");
  if (lock.empty()) return true;
  for (int i = 0; i < 10; i++) {  // after a restart, the old one takes a moment to go
#if defined(_WIN32)
    const int n = MultiByteToWideChar(CP_UTF8, 0, lock.c_str(), -1, nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, lock.c_str(), -1, &w[0], n);
    const HANDLE h = CreateFileW(w.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE || GetLastError() != ERROR_SHARING_VIOLATION) return SDL_RemovePath(show.c_str()), true;  // held until it ends
#else
    const int fd = open(lock.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (fd < 0 || flock(fd, LOCK_EX | LOCK_NB) == 0) return SDL_RemovePath(show.c_str()), true;
    close(fd);
#endif
    SDL_Delay(100);
  }
  if (SDL_IOStream *f = SDL_IOFromFile(show.c_str(), "wb")) SDL_CloseIO(f);
  return false;
#else
  return true;
#endif
}

static void startedAgain() {
  static uint64_t next = 0;
  static const std::string show = besides(".show");
  if (show.empty() || SDL_GetTicks() < next) return;
  next = SDL_GetTicks() + 400;
  if (SDL_GetPathInfo(show.c_str(), nullptr) && SDL_RemovePath(show.c_str())) showClock();
}

static SDL_HitTestResult SDLCALL barDrags(SDL_Window *w, const SDL_Point *p, void *) {
  int ww, wh;
  SDL_GetWindowSize(w, &ww, &wh);
  const float x = (float)p->x * LW / SDL_max(1, ww), y = (float)p->y * LH / SDL_max(1, wh);
  return y < BAR && btnAt(x, y) < 0 ? SDL_HITTEST_DRAGGABLE : SDL_HITTEST_NORMAL;
}

static bool onSomeScreen(int x, int y) {  // the monitor it was on may be gone
  const SDL_Rect r{x, y, LW * dp.scale, LH * dp.scale};
  int n = 0;
  bool ok = false;
  SDL_DisplayID *d = SDL_GetDisplays(&n);
  for (int i = 0; i < n; i++) {
    SDL_Rect u, both;
    ok |= SDL_GetDisplayUsableBounds(d[i], &u) && SDL_GetRectIntersection(&r, &u, &both) && both.w > r.w / 3 && both.h > r.h / 3;
  }
  SDL_free(d);
  return ok;
}

static bool closeClock() {  // false: nothing is left, so the app is done
  if (!palStays()) return false;
  letterHome = false;
  if (needsPal()) pageClose();
  SDL_HideWindow(win);  // the pal is still out: double-click it (or the tray) for the clock
  saveDeskPrefs();
  return true;
}

static bool press(int b) {  // false: quit
  switch (b) {
    case B_PAL: setWalk(!dp.walk); break;
    case B_SIZE: setScale(dp.scale % 4 + 1), saveDeskPrefs(); break;
    case B_TOP: setTop(!dp.top), saveDeskPrefs(); break;
    case B_SETTINGS: openSettings(); break;
    case B_HELP: help = !help; break;
    case B_CLOSE: return closeClock();
    default: break;
  }
  traySync();
  return true;
}

void netbgDeskSync();  // netbg_desk.cpp
void deskClockStart(int64_t sec);  // shim/shim.cpp

// ---- SDL ----

SDL_AppResult SDL_AppInit(void **, int argc, char *argv[]) {
  argc0 = argc;
  argv0 = argv;
  exePath = argv[0];
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__) && defined(__linux__)
  char self[1024];
  const ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
  if (n > 0) self[n] = 0, exePath = self;
#endif
  for (int i = 1; i < argc; i++) {
    const std::string a = argv[i];
    if (a == "--headless" && i + 1 < argc) headless = true, scriptArg = argv[++i];
    else if (a == "--settings" && i + 1 < argc) settingsArg = argv[++i];
    else if (a == "--walk") walkArg = true;
    else if (a == "--help" || a == "-h") {
      printf("desk-pal [--walk] [--settings FILE] [--headless SCRIPT]\n");
      return SDL_APP_SUCCESS;
    }
  }
  SDL_SetAppMetadata("Desk Pal", nullptr, "desk.pal");
  if (headless) {
    if (!SDL_Init(0)) return SDL_APP_FAILURE;
    deskClockStart(1795435200);  // 2026-11-23 08:00 UTC: the same start every run (shim.cpp)
    firstStart();
    setup();
    const int rc = runScript(scriptArg.c_str());
    prefs::save();
    return rc ? SDL_APP_FAILURE : SDL_APP_SUCCESS;
  }
#if defined(__linux__)
  // The pal on the taskbar needs to place its window, which Wayland doesn't allow: X11 (XWayland).
  if (!getenv("SDL_VIDEO_DRIVER")) SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "x11,wayland");
#endif
  SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    SDL_Log("SDL: %s", SDL_GetError());
    return SDL_APP_FAILURE;
  }
  if (!onlyOne()) return SDL_APP_SUCCESS;
  firstStart();
  loadDeskPrefs();
  started = true;
  if (walkArg) dp.walk = true;
  win = SDL_CreateWindow("Desk Pal", LW * dp.scale, LH * dp.scale, SDL_WINDOW_BORDERLESS | SDL_WINDOW_TRANSPARENT | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN);
  if (!win) {
    SDL_Log("window: %s", SDL_GetError());
    return SDL_APP_FAILURE;
  }
  ren = SDL_CreateRenderer(win, nullptr);
  if (!ren) {
    SDL_Log("renderer: %s", SDL_GetError());
    return SDL_APP_FAILURE;
  }
  SDL_SetRenderLogicalPresentation(ren, LW, LH, SDL_LOGICAL_PRESENTATION_INTEGER_SCALE);
  tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING, SW, SH);
  SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
  if (dp.placed && onSomeScreen(dp.x, dp.y)) SDL_SetWindowPosition(win, dp.x, dp.y);
  const char *driver = SDL_GetCurrentVideoDriver();
  if (BAR && driver && !strcmp(driver, "wayland")) SDL_SetWindowHitTest(win, barDrags, nullptr);  // it moves the window itself
  setTop(dp.top);
  SDL_ShowWindow(win);
  const SDL_AudioSpec spec{SDL_AUDIO_F32, 1, 48000};
  if (SDL_InitSubSystem(SDL_INIT_AUDIO)) audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
  if (audio) SDL_ResumeAudioStreamDevice(audio);
#if !defined(__EMSCRIPTEN__)
  std::thread(stdinReader).detach();
#endif
  setup();
  trayStart();
  traySync();
  present();
  return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppEvent(void *, SDL_Event *e) {
  if (e->type == SDL_EVENT_QUIT) return SDL_APP_SUCCESS;
  if ((e->type >= SDL_EVENT_WINDOW_FIRST && e->type <= SDL_EVENT_WINDOW_LAST) || e->type == SDL_EVENT_RENDER_TARGETS_RESET) redraw = true, roam::redraw();
  if (e->type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
    return e->window.windowID != SDL_GetWindowID(win) || closeClock() ? SDL_APP_CONTINUE : SDL_APP_SUCCESS;
  if (e->type == SDL_EVENT_MOUSE_BUTTON_DOWN) {  // X11 can send one press twice
    static uint64_t last = 0;
    const uint64_t was = last;
    last = e->button.timestamp;
    if (was && last - was < SDL_MS_TO_NS(30)) return SDL_APP_CONTINUE;
  }
  const roam::Did did = roam::event(*e);
  if (did != roam::NOTHING) {
    palEvent(did);
    return SDL_APP_CONTINUE;
  }
  if (e->type >= SDL_EVENT_MOUSE_MOTION && e->type <= SDL_EVENT_MOUSE_WHEEL && e->button.windowID != SDL_GetWindowID(win))
    return SDL_APP_CONTINUE;
  SDL_ConvertEventToRenderCoordinates(ren, e);
  switch (e->type) {
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
      downOn = e->button.button == SDL_BUTTON_LEFT ? btnAt(e->button.x, e->button.y) : -1;
      if (downOn >= 0) break;  // it acts when the mouse comes up: the window can't be hidden before that
      if (BAR && (e->button.y < BAR || e->button.button == SDL_BUTTON_RIGHT)) {  // by the bar, or anywhere with the right button
        moving = true;
        SDL_GetGlobalMouseState(&grabX, &grabY);
        SDL_GetWindowPosition(win, &grabWX, &grabWY);
        SDL_CaptureMouse(true);
        break;
      }
      if (e->button.button != SDL_BUTTON_LEFT) break;
      if (help) {
        help = false;
        break;
      }
      if (SCREEN.in(e->button.x, e->button.y)) {
        touching = true;
        touchX = (int)(e->button.x - SCREEN.x);
        touchY = (int)(e->button.y - SCREEN.y);
      }
      break;
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
      if (e->window.windowID == SDL_GetWindowID(win)) mouseX = mouseY = -1;
      break;
    case SDL_EVENT_MOUSE_MOTION:
      mouseX = e->motion.x, mouseY = e->motion.y;
      if (moving) {
        float gx, gy;
        SDL_GetGlobalMouseState(&gx, &gy);
        SDL_SetWindowPosition(win, grabWX + (int)(gx - grabX), grabWY + (int)(gy - grabY));
        break;
      }
      if (touching) {
        touchX = (int)(e->motion.x - SCREEN.x);
        touchY = (int)(e->motion.y - SCREEN.y);
      }
      break;
    case SDL_EVENT_MOUSE_BUTTON_UP:
      if (moving) {
        moving = false;
        SDL_CaptureMouse(false);
        saveDeskPrefs();
      }
      if (e->button.button == SDL_BUTTON_LEFT) {
        touching = false;
        const int b = downOn;
        downOn = -1;
        if (b >= 0 && b == btnAt(e->button.x, e->button.y) && !press(b)) return SDL_APP_SUCCESS;
      }
      break;
    case SDL_EVENT_KEY_DOWN:
      if (pageTyping()) {  // the keyboard page is open: keys write, the shortcuts wait
        typeKey(e->key.key, e->key.mod, e->key.repeat);
        break;
      }
      if (e->key.repeat) break;
      switch (e->key.key) {
        case SDLK_B: bootKey = true; break;
        case SDLK_W: setWalk(!dp.walk), traySync(); break;
        case SDLK_P: morePals(), traySync(); break;
        case SDLK_T: setTop(!dp.top), traySync(), say(dp.top ? "Always on top" : "Not on top"), saveDeskPrefs(); break;
        case SDLK_M: toggleSound(), traySync(); break;
        case SDLK_S: saveShot(); break;
        case SDLK_COMMA: openSettings(); break;
        case SDLK_H:
        case SDLK_F1: help = !help; break;
        case SDLK_ESCAPE: help = false; break;
        case SDLK_1: case SDLK_2: case SDLK_3: case SDLK_4: setScale((int)(e->key.key - SDLK_0)), saveDeskPrefs(); break;
        default: break;
      }
      break;
    case SDL_EVENT_KEY_UP:
      if (e->key.key == SDLK_B) bootKey = false;
      break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
      touching = bootKey = false;
      break;
    default: break;
  }
  return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppIterate(void *) {
  if (quitting) return SDL_APP_SUCCESS;
  switch (trayAction.exchange(TRAY_NONE)) {
    case TRAY_SHOW: showClock(); break;
    case TRAY_WALK: setWalk(!dp.walk); break;
    case TRAY_PALS: morePals(), traySync(); break;
    case TRAY_TOP: setTop(!dp.top), saveDeskPrefs(); break;
    case TRAY_SOUND: toggleSound(); break;
    case TRAY_SETTINGS: SDL_ShowWindow(win), openSettings(); break;
    case TRAY_NEW:
      if (ota::releaseUrl()[0]) host::openUrl(ota::releaseUrl());
      break;
    case TRAY_QUIT: return SDL_APP_SUCCESS;
    default: break;
  }
  if (trayAction == TRAY_NONE) traySync();
  static uint64_t last = SDL_GetTicks();
  const uint64_t start = SDL_GetTicks();
  const float dt = SDL_min(0.1f, (start - last) / 1000.0f);
  last = start;
  netbgDeskSync();
#if defined(__EMSCRIPTEN__)
  for (int i = 0; i < 4; i++) loop();
#else
  do loop();
  while (SDL_GetTicks() - start < 15);
#endif
  checkLetters();
#if !defined(__EMSCRIPTEN__)
  palUpdate(SDL_GetTicks(), dt);
  startedAgain();
#endif
  present();
  for (;;) {
    std::string c;
    {
      std::lock_guard<std::mutex> l(serialMu);
      if (deskCmds.empty()) break;
      c = deskCmds.front();
      deskCmds.pop_front();
    }
    deskCommand(c);
  }
  return SDL_APP_CONTINUE;
}

void SDL_AppQuit(void *, SDL_AppResult result) {
  if (!headless && !started) return;
  if (!headless) saveDeskPrefs();
  house::leave();  // its pal can move on right away
  prefs::save();
  roam::stop();
  if (tray) SDL_DestroyTray(tray);
#if !defined(__EMSCRIPTEN__)
  SDL_Quit();
  fflush(stdout);
  _Exit(result == SDL_APP_FAILURE);  // a normal exit waits for the threads that read the console and the network
#endif
}
