// Desk Pal for the computer: the board's firmware (setup() and loop() from main.cpp) running in a
// window, with the mouse as the finger. Windows, macOS and Linux, and the browser (Emscripten).
//
//   desk-pal                      the window
//   desk-pal --walk               and the pal out on the taskbar
//   desk-pal --headless SCRIPT    no window: runs a script and saves screenshots (docs/media)
//   desk-pal --settings FILE      keep the settings in FILE instead of the usual place
//
// What's added around the firmware: a bezel with the BOOT button and the RGB LED, the pal walking
// along the top of the taskbar, desktop notifications and a chime for letters and messages, a
// tray menu, and the settings page opened in the browser.
#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#elif defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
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
#include "settings.h"
#include "skins.h"
#include "pet.h"
#include "text.h"
#include "zones_data.h"

extern TFT_eSPI tft;  // main.cpp
void setup();
void loop();

namespace {

constexpr int SW = 320, SH = 240;            // the screen
constexpr int PAD = 12, STRIP = 24;          // the bezel around it, and the strip below
constexpr int LW = SW + 2 * PAD, LH = SH + PAD + STRIP;
struct Box {
  int x, y, w, h;
  bool in(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
};
constexpr Box SCREEN{PAD, PAD, SW, SH}, BOOT{LW - PAD - 44, PAD + SH + 6, 44, 13};

// ---- the app's state ----

bool headless = false, walkArg = false;
std::string settingsArg, scriptArg, exePath;
int argc0;
char **argv0;
uint64_t virtualMs = 0;

std::mutex serialMu;
std::deque<char> serialIn;
bool touching = false, bootKey = false, bootMouse = false;
int touchX = 0, touchY = 0, backlightLevel = 255;
bool led[3] = {true, true, true};  // the pins' levels: the LED is lit by a low one

SDL_Window *win = nullptr;
SDL_Renderer *ren = nullptr;
SDL_Texture *tex = nullptr;
SDL_AudioStream *audio = nullptr;
uint64_t lastPresent = 0;
bool help = false, quitting = false;
std::string shotNext, walkShotNext;  // console "desk shot": saved with the next frame
bool windowPng(SDL_Renderer *r, const std::string &path);
std::string toast;
uint64_t toastUntil = 0;

struct DeskPrefs {
  int scale = 2;
  bool top = false, walk = false, sound = true;
  int x = -1, y = -1;
  int letter = -1;  // the newest letter it told her about
} dp;

void loadDeskPrefs() {
  Preferences p;
  p.begin("desk", true);
  dp.scale = SDL_clamp(p.getInt("scale", 2), 1, 4);
  dp.top = p.getBool("top", false);
  dp.walk = p.getBool("walk", false);
  dp.sound = p.getBool("sound", true);
  dp.x = p.getInt("x", -1);
  dp.y = p.getInt("y", -1);
  dp.letter = p.getInt("letter", -1);
  p.end();
}

void saveDeskPrefs() {
  if (win && !headless) {
    int x, y;
    if (SDL_GetWindowPosition(win, &x, &y)) dp.x = x, dp.y = y;
  }
  Preferences p;
  p.begin("desk", false);
  p.putInt("scale", dp.scale);
  p.putBool("top", dp.top);
  p.putBool("walk", dp.walk);
  p.putBool("sound", dp.sound);
  p.putInt("x", dp.x);
  p.putInt("y", dp.y);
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

void fillRound(int x, int y, int w, int h, int r) {
  for (int i = 0; i < r; i++) {  // rows of the rounded corners
    const float d = r - i - 0.5f;
    const int in = (int)SDL_ceilf(r - SDL_sqrtf((float)r * r - d * d));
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
    "W          walk on the taskbar",
    "T          always on top",
    "M          sounds on or off",
    "S          save a screenshot",
    ",          settings (in the browser)",
    "1 to 4     window size",
    "H          close this",
};

void present() {
  if (!ren) return;
  lastPresent = SDL_GetTicks();
  SDL_UpdateTexture(tex, nullptr, tft.screen(), SW * 2);
  const int lit = backlightLevel <= 0 ? 0 : 70 + backlightLevel * 185 / 255;
  SDL_SetTextureColorMod(tex, lit, lit, lit);
  color(0x16141b);
  SDL_RenderClear(ren);
  color(0x3b3647);
  fillRound(0, 0, LW, LH, 10);
  color(0x4a4459);
  SDL_FRect hi{10, 1, LW - 20, 1};
  SDL_RenderFillRect(ren, &hi);
  color(0x0c0b0f);
  SDL_FRect well{PAD - 2, PAD - 2, SW + 4, SH + 4};
  SDL_RenderFillRect(ren, &well);
  SDL_FRect dst{(float)SCREEN.x, (float)SCREEN.y, SW, SH};
  SDL_RenderTexture(ren, tex, nullptr, &dst);
  // the strip: name, LED, hint, BOOT
  const float ty = PAD + SH + 9;
  color(0xa59bc0);
  SDL_RenderDebugText(ren, PAD, ty, "desk pal");
  const bool r = !led[0], g = !led[1], b = !led[2];
  color(r || g || b ? (r ? 0xff3040 : 0) | (g ? 0x30ff60 : 0) | (b ? 0x4080ff : 0) : 0x2a2632);
  fillRound(PAD + 70, (int)ty, 7, 7, 2);
  color(0x766d8c);
  const bool showToast = !toast.empty() && SDL_GetTicks() < toastUntil;
  SDL_RenderDebugText(ren, PAD + 88, ty, showToast ? toast.c_str() : "H: help");
  color(bootKey || bootMouse ? 0x5c5570 : 0x2b2735);
  fillRound(BOOT.x, BOOT.y, BOOT.w, BOOT.h, 3);
  color(0xa59bc0);
  SDL_RenderDebugText(ren, BOOT.x + 6, BOOT.y + 3, "BOOT");
  if (help) {
    color(0x000000, 215);
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    SDL_RenderFillRect(ren, &dst);
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);
    for (int i = 0; i < (int)SDL_arraysize(HELP); i++) {
      color(i == 0 ? 0xffd34d : 0xe8e4f0);
      SDL_RenderDebugText(ren, PAD + 16, PAD + 22 + i * 16, HELP[i]);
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

// ---- the pal on the taskbar ----

struct Walker {
  SDL_Window *w = nullptr;
  SDL_Renderer *r = nullptr;
  SDL_Texture *t = nullptr;
  int bw = 0, bh = 0, zoom = 2;  // its picture (screen pixels), and how much bigger it's shown
  SDL_Rect area{};               // where it can walk: the top of the taskbar
  float x = 0;
  int dir = 1;
  Act act = ACT_IDLE;
  int frame = 0;
  uint64_t frameAt = 0, until = 0, lastClick = 0, shapeAt = 0;
  bool once = false;  // back to idle after this animation
  struct Heart {
    float x, y;
    uint64_t born;
  };
  std::vector<Heart> hearts;
  std::vector<uint16_t> a, b;
  std::vector<uint8_t> rgba;
} wk;

constexpr int HEADROOM = 14;  // above the pal, for hearts

bool nightNow() {
  tm t;
  return getLocalTime(&t, 0) && inNight(t.tm_hour * 60 + t.tm_min);
}

void walkerAct(Act a, uint64_t now, uint64_t ms, bool once = false) {
  wk.act = a;
  wk.frame = 0;
  wk.frameAt = now;
  wk.until = now + ms;
  wk.once = once;
}

void walkerArea() {
  SDL_DisplayID d = SDL_GetDisplayForWindow(win);
  if (!d) d = SDL_GetPrimaryDisplay();
  if (!SDL_GetDisplayUsableBounds(d, &wk.area)) SDL_GetDisplayBounds(d, &wk.area);
}

void walkerStop() {
  if (wk.t) SDL_DestroyTexture(wk.t);
  if (wk.r) SDL_DestroyRenderer(wk.r);
  if (wk.w) SDL_DestroyWindow(wk.w);
  wk.t = nullptr, wk.r = nullptr, wk.w = nullptr;
}

bool walkerStart() {
  if (wk.w) return true;
  wk.bw = skinW() + 16;
  wk.bh = skinH() + HEADROOM;
  walkerArea();
  wk.zoom = wk.area.h >= 1400 ? 3 : 2;
  const SDL_WindowFlags f = SDL_WINDOW_BORDERLESS | SDL_WINDOW_TRANSPARENT | SDL_WINDOW_ALWAYS_ON_TOP | SDL_WINDOW_UTILITY |
                            SDL_WINDOW_NOT_FOCUSABLE | SDL_WINDOW_HIDDEN;
  wk.w = SDL_CreateWindow("Desk Pal", wk.bw * wk.zoom, wk.bh * wk.zoom, f);
  if (!wk.w) {
    say("Can't walk here");
    SDL_Log("walker: %s", SDL_GetError());
    return false;
  }
  wk.r = SDL_CreateRenderer(wk.w, nullptr);
  wk.t = wk.r ? SDL_CreateTexture(wk.r, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, wk.bw, wk.bh) : nullptr;
  if (!wk.t) {
    walkerStop();
    return false;
  }
  SDL_SetTextureScaleMode(wk.t, SDL_SCALEMODE_NEAREST);
  SDL_SetTextureBlendMode(wk.t, SDL_BLENDMODE_BLEND);
  wk.x = (float)(wk.area.x + wk.area.w / 2);
  wk.dir = SDL_rand(2) ? 1 : -1;
  walkerAct(ACT_WAVE, SDL_GetTicks(), 2500, true);
  SDL_ShowWindow(wk.w);
  return true;
}

void walkerHeart() {
  const uint64_t now = SDL_GetTicks();
  for (int i = 0; i < 3; i++)
    wk.hearts.push_back({(float)(wk.bw / 2 - 10 + SDL_rand(20)), (float)(HEADROOM + 6 + SDL_rand(6)), now + (uint64_t)i * 180});
}

const uint8_t HEART_PX[5] = {0b01010, 0b11111, 0b11111, 0b01110, 0b00100};

void walkerDraw(uint64_t now) {
  const int skin = petSkin();
  wk.a.assign((size_t)wk.bw * wk.bh, 0x0000);
  wk.b.assign((size_t)wk.bw * wk.bh, 0xFFFF);
  const bool flip = wk.dir < 0 && (wk.act == ACT_WALK || wk.act == ACT_CARRY);
  const int fr = SDL_min(wk.frame, skinFrames(skin, wk.act) - 1);
  skinDraw(skin, wk.act, SDL_max(fr, 0), flip, wk.a.data(), wk.bw, wk.bh, 8, HEADROOM);
  skinDraw(skin, wk.act, SDL_max(fr, 0), flip, wk.b.data(), wk.bw, wk.bh, 8, HEADROOM);
  wk.rgba.assign((size_t)wk.bw * wk.bh * 4, 0);
  for (int i = 0; i < wk.bw * wk.bh; i++) {
    if (wk.a[i] == 0x0000 && wk.b[i] == 0xFFFF) continue;  // drawn on neither: see-through
    const uint16_t c = (uint16_t)((wk.a[i] >> 8) | (wk.a[i] << 8));  // sprite buffers are byte-swapped
    uint8_t *o = &wk.rgba[(size_t)i * 4];
    o[0] = (uint8_t)(((c >> 11) & 31) * 255 / 31);
    o[1] = (uint8_t)(((c >> 5) & 63) * 255 / 63);
    o[2] = (uint8_t)((c & 31) * 255 / 31);
    o[3] = 255;
  }
  for (auto &h : wk.hearts) {
    if (now < h.born) continue;
    const float age = (now - h.born) / 1000.0f;
    const int hx = (int)h.x, hy = (int)(h.y - age * 14);
    const uint8_t alpha = (uint8_t)(255 * SDL_max(0.0f, 1.0f - age / 1.2f));
    for (int y = 0; y < 5; y++)
      for (int x = 0; x < 5; x++)
        if (HEART_PX[y] >> (4 - x) & 1) {
          const int px = hx + x, py = hy + y;
          if (px < 0 || py < 0 || px >= wk.bw || py >= wk.bh) continue;
          uint8_t *o = &wk.rgba[(size_t)(py * wk.bw + px) * 4];
          o[0] = 255, o[1] = 96, o[2] = 160, o[3] = alpha;
        }
  }
  wk.hearts.erase(std::remove_if(wk.hearts.begin(), wk.hearts.end(), [&](const Walker::Heart &h) { return now > h.born + 1200; }),
                  wk.hearts.end());
  SDL_UpdateTexture(wk.t, nullptr, wk.rgba.data(), wk.bw * 4);
  SDL_SetRenderDrawColor(wk.r, 0, 0, 0, 0);
  SDL_RenderClear(wk.r);
  SDL_RenderTexture(wk.r, wk.t, nullptr, nullptr);
  if (!walkShotNext.empty()) {
    printf("desk: %s\n", windowPng(wk.r, walkShotNext) ? "saved" : SDL_GetError());
    fflush(stdout);
    walkShotNext.clear();
  }
  SDL_RenderPresent(wk.r);
  if (now >= wk.shapeAt) {  // clicks go through the see-through parts (where the system can)
    wk.shapeAt = now + 250;
    SDL_Surface *s = SDL_CreateSurfaceFrom(wk.bw, wk.bh, SDL_PIXELFORMAT_RGBA32, wk.rgba.data(), wk.bw * 4);
    if (s) {
      SDL_Surface *big = SDL_ScaleSurface(s, wk.bw * wk.zoom, wk.bh * wk.zoom, SDL_SCALEMODE_NEAREST);
      SDL_SetWindowShape(wk.w, big ? big : s);
      if (big) SDL_DestroySurface(big);
      SDL_DestroySurface(s);
    }
  }
}

void walkerUpdate(uint64_t now, float dt) {
  if (!wk.w) return;
  const int skin = petSkin();
  const bool letter = [] {
    tm t;
    return getLocalTime(&t, 0) && letters::waiting(t, cfg.wake) >= 0;
  }();
  // Next frame of the animation.
  const int frames = SDL_max(1, skinFrames(skin, wk.act));
  uint16_t ms = skinMs(skin, wk.act, SDL_min(wk.frame, frames - 1));
  if (wk.act == ACT_LOOK) ms = 600;  // look frames hold: glance around now and then
  if (ms && now - wk.frameAt >= ms) {
    wk.frameAt = now;
    wk.frame++;
    if (wk.frame >= frames) {
      if (wk.once) wk.until = now;
      wk.frame = wk.act == ACT_LOOK ? SDL_rand(frames) : 0;
    }
  }
  // What to do next.
  if (now >= wk.until) {
    if (nightNow()) walkerAct(ACT_SLEEP, now, 60000);
    else {
      const int r = SDL_rand(100);
      if (wk.act != ACT_WALK && wk.act != ACT_CARRY && r < 60) walkerAct(letter ? ACT_CARRY : ACT_WALK, now, 3000 + SDL_rand(7000));
      else if (r < 70) walkerAct(ACT_LOOK, now, 2500);
      else if (r < 76) walkerAct(ACT_WAVE, now, 2000, true);
      else if (r < 80) walkerAct(ACT_HAPPY, now, 2000, true);
      else walkerAct(ACT_IDLE, now, 2000 + SDL_rand(4000));
    }
  }
  // Walk, and turn at the edges.
  walkerArea();
  const float w = (float)(wk.bw * wk.zoom), left = (float)wk.area.x, right = (float)(wk.area.x + wk.area.w) - w;
  if (wk.act == ACT_WALK || wk.act == ACT_CARRY) {
    wk.x += wk.dir * dt * 18.0f * wk.zoom;
    if (wk.x < left) wk.x = left, wk.dir = 1;
    if (wk.x > right) wk.x = right, wk.dir = -1;
  }
  wk.x = SDL_clamp(wk.x, left, SDL_max(left, right));
  SDL_SetWindowPosition(wk.w, (int)wk.x, wk.area.y + wk.area.h - wk.bh * wk.zoom);
  walkerDraw(now);
}

void walkerClick() {
  const uint64_t now = SDL_GetTicks();
  if (now - wk.lastClick < 400) {  // a double click: the clock
    SDL_ShowWindow(win);
    SDL_RaiseWindow(win);
  } else {
    walkerAct(SDL_rand(2) ? ACT_PETTED : ACT_HAPPY, now, 1800, true);
    walkerHeart();
  }
  wk.lastClick = now;
}

void setWalk(bool on) {
  dp.walk = on;
  if (on) {
    if (!walkerStart()) dp.walk = false;
  } else {
    walkerStop();
    if (win) SDL_ShowWindow(win);
  }
  saveDeskPrefs();
}

// ---- the tray menu ----

SDL_Tray *tray = nullptr;
SDL_TrayMenu *trayMenu = nullptr;
SDL_TrayEntry *trayWalk = nullptr, *trayTop = nullptr, *traySound = nullptr, *trayNew = nullptr;
std::string trayNewFor;  // the version trayNew is about
enum TrayAction { TRAY_NONE, TRAY_SHOW, TRAY_WALK, TRAY_TOP, TRAY_SOUND, TRAY_SETTINGS, TRAY_NEW, TRAY_QUIT };
std::atomic<int> trayAction{TRAY_NONE};

void SDLCALL onTray(void *what, SDL_TrayEntry *) { trayAction = (int)(intptr_t)what; }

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
  trayWalk = add("Walk on the taskbar", SDL_TRAYENTRY_CHECKBOX | (dp.walk ? SDL_TRAYENTRY_CHECKED : 0), TRAY_WALK);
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
  if (trayTop) SDL_SetTrayEntryChecked(trayTop, dp.top);
  if (traySound) SDL_SetTrayEntryChecked(traySound, dp.sound);
}

void toggleSound() {
  dp.sound = !dp.sound;
  say(dp.sound ? "Sounds on" : "Sounds off");
  saveDeskPrefs();
}

// ---- headless runs ----

void runLoopFor(uint64_t ms) {
  const uint64_t end = virtualMs + ms;
  while (virtualMs < end) {
    loop();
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

// "desk shot FILE" (the window, bezel and all), "desk walkshot FILE" (the pal on the taskbar),
// "desk key K" (press a key: w, t, m, s, h, 1 to 4).
void deskCommand(const std::string &c) {
  char a[512] = "";
  if (sscanf(c.c_str(), "shot %511s", a) == 1) shotNext = a;
  else if (sscanf(c.c_str(), "walkshot %511s", a) == 1) walkShotNext = a;
  else if (sscanf(c.c_str(), "key %511s", a) == 1) {
    SDL_Event e{};
    e.type = SDL_EVENT_KEY_DOWN;
    e.key.key = SDL_GetKeyFromName(a);
    e.key.windowID = SDL_GetWindowID(win);
    SDL_PushEvent(&e);
    e.type = SDL_EVENT_KEY_UP;
    SDL_PushEvent(&e);
  } else printf("desk: shot FILE, walkshot FILE, key K\n");
  fflush(stdout);
}

}  // namespace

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

bool host::bootButton() { return bootKey || bootMouse; }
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

void host::popup(const char *title, const char *text) { desktopNotify(title, text); }

bool host::isHeadless() { return headless; }

void host::heartSent(bool ok) {
  if (ok) {
    chime(1);
    if (wk.w) walkerHeart();
  }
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
  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO)) {
    SDL_Log("SDL: %s", SDL_GetError());
    return SDL_APP_FAILURE;
  }
  firstStart();
  loadDeskPrefs();
  if (walkArg) dp.walk = true;
  win = SDL_CreateWindow("Desk Pal", LW * dp.scale, LH * dp.scale, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN);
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
  if (dp.x >= 0 && dp.y >= 0) SDL_SetWindowPosition(win, dp.x, dp.y);
  setTop(dp.top);
  SDL_ShowWindow(win);
  const SDL_AudioSpec spec{SDL_AUDIO_F32, 1, 48000};
  audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
  if (audio) SDL_ResumeAudioStreamDevice(audio);
#if !defined(__EMSCRIPTEN__)
  std::thread(stdinReader).detach();
#endif
  setup();
  trayStart();
  if (dp.walk && !walkerStart()) dp.walk = false;
  traySync();
  present();
  return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppEvent(void *, SDL_Event *e) {
  if (e->type == SDL_EVENT_QUIT) return SDL_APP_SUCCESS;
  if (e->type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
    if (wk.w && e->window.windowID == SDL_GetWindowID(wk.w)) return SDL_APP_CONTINUE;
    if (dp.walk) {  // the pal is still out: double-click it (or the tray) for the clock
      SDL_HideWindow(win);
      return SDL_APP_CONTINUE;
    }
    return SDL_APP_SUCCESS;
  }
  if (wk.w && (e->type == SDL_EVENT_MOUSE_BUTTON_DOWN) && e->button.windowID == SDL_GetWindowID(wk.w)) {
    walkerClick();
    return SDL_APP_CONTINUE;
  }
  if (e->type >= SDL_EVENT_MOUSE_MOTION && e->type <= SDL_EVENT_MOUSE_BUTTON_UP && e->button.windowID != SDL_GetWindowID(win))
    return SDL_APP_CONTINUE;
  SDL_ConvertEventToRenderCoordinates(ren, e);
  switch (e->type) {
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
      if (e->button.button != SDL_BUTTON_LEFT) break;
      if (help) {
        help = false;
        break;
      }
      if (SCREEN.in(e->button.x, e->button.y)) {
        touching = true;
        touchX = (int)(e->button.x - SCREEN.x);
        touchY = (int)(e->button.y - SCREEN.y);
      } else if (BOOT.in(e->button.x, e->button.y)) {
        bootMouse = true;
      }
      break;
    case SDL_EVENT_MOUSE_MOTION:
      if (touching) {
        touchX = (int)(e->motion.x - SCREEN.x);
        touchY = (int)(e->motion.y - SCREEN.y);
      }
      break;
    case SDL_EVENT_MOUSE_BUTTON_UP:
      if (e->button.button == SDL_BUTTON_LEFT) touching = bootMouse = false;
      break;
    case SDL_EVENT_KEY_DOWN:
      if (e->key.repeat) break;
      switch (e->key.key) {
        case SDLK_B: bootKey = true; break;
        case SDLK_W: setWalk(!dp.walk), traySync(), say(dp.walk ? "Out for a walk" : "Back home"); break;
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
      touching = bootMouse = bootKey = false;
      break;
    default: break;
  }
  return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppIterate(void *) {
  if (quitting) return SDL_APP_SUCCESS;
  switch (trayAction.exchange(TRAY_NONE)) {
    case TRAY_SHOW: SDL_ShowWindow(win), SDL_RaiseWindow(win); break;
    case TRAY_WALK: setWalk(!dp.walk); break;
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
  walkerUpdate(SDL_GetTicks(), dt);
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

void SDL_AppQuit(void *, SDL_AppResult) {
  if (!headless) saveDeskPrefs();
  house::leave();  // its pal can move on right away
  prefs::save();
  walkerStop();
  if (tray) SDL_DestroyTray(tray);
}
