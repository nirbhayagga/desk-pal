#include "roam.h"

#include <TFT_eSPI.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <string>
#include <vector>
#include "mate.h"
#include "pet.h"
#include "settings.h"
#include "skins.h"
#include "talk.h"
#include "wins.h"

extern TFT_eSPI tft;
bool windowPng(SDL_Renderer *r, const std::string &path);  // desk.cpp

namespace {

// Sizes are in art pixels (one is `px` screen pixels); places are in screen pixels.
constexpr int PW = 32, PH = 38;         // a pet's picture
constexpr int BW = 13, BH = 16;         // a balloon
constexpr int STRING = 9;               // from its hand up to the balloon
constexpr int HEAD = BH + STRING + 2;   // room above it, for the balloon, hearts and the bubble
constexpr int BUBBLE_W = 200, BUBBLE_H = 26;  // its own pixels, `bs` screen pixels each

enum Mode { GROUND, FALL, FLOAT, HELD };

struct Top {  // something to stand on
  uint64_t id;
  float x0, x1, y;
};

int px = 3, bs = 2, W = 0, H = 0;      // every pal is the same size
std::vector<wins::Win> others;
std::vector<Top> tops;
std::vector<Top> floors;               // the screens' taskbars (they're in tops too)
std::vector<SDL_Rect> screens;         // the same screens, without the taskbar
std::vector<SDL_Rect> fulls;           // and with it
uint64_t listAt = 0;
SDL_Window *clock_ = nullptr;          // where they come out
int wheel = 0;                         // the mouse wheel on one of them: bigger or smaller

bool is(uint64_t t, uint64_t now) { return t && now >= t; }

float half() { return 12.0f * px; }  // half of what it needs to stand on


// ---- what there is to stand on ----

void cut(std::vector<SDL_FPoint> &parts, float a, float b) {  // takes a..b out of the stretches
  std::vector<SDL_FPoint> left;
  for (const SDL_FPoint &p : parts) {
    if (b <= p.x || a >= p.y) {
      left.push_back(p);
      continue;
    }
    if (a > p.x) left.push_back({p.x, a});
    if (b < p.y) left.push_back({b, p.y});
  }
  parts.swap(left);
}

void findTops() {
  tops.clear();
  wins::list(others);
  for (auto &w : others)
    if (w.mine) w.r.y += roam::clockTop, w.r.h -= roam::clockTop;
  int n = 0;
  SDL_DisplayID *ds = SDL_GetDisplays(&n);
  screens.clear();
  fulls.clear();
  for (int i = 0; i < n; i++) {
    SDL_Rect u, all;
    if (!SDL_GetDisplayBounds(ds[i], &all)) continue;
    if (!SDL_GetDisplayUsableBounds(ds[i], &u)) u = all;
    screens.push_back(u);
    tops.push_back({ds[i], (float)u.x, (float)(u.x + u.w), (float)(u.y + u.h)});
    fulls.push_back(all);
  }
  SDL_free(ds);
  floors = tops;
  for (size_t i = 0; i < others.size(); i++) {
    const SDL_Rect &r = others[i].r;
    if (r.w < 4 * half() || r.h < 40) continue;
    for (const SDL_Rect &u : screens) {
      if (r.y - PH * px < u.y || r.y > u.y + u.h - 20) continue;  // no room over it, or it's on the taskbar anyway
      const float x0 = (float)std::max(r.x, u.x), x1 = (float)std::min(r.x + r.w, u.x + u.w);
      if (x1 - x0 < 2 * half()) continue;
      std::vector<SDL_FPoint> parts{{x0, x1}};
      for (size_t k = 0; k < i; k++) {  // behind another window there's nothing to see it stand on
        const SDL_Rect &f = others[k].r;
        if (f.y <= r.y && f.y + f.h > r.y) cut(parts, (float)f.x, (float)(f.x + f.w));
      }
      for (const SDL_FPoint &p : parts)
        if (p.y - p.x >= 2 * half()) tops.push_back({others[i].id, p.x, p.y, (float)r.y});
    }
  }
}

const Top *under(uint64_t id, float x) {
  for (const Top &t : tops)
    if (t.id == id && x >= t.x0 && x <= t.x1) return &t;
  return nullptr;
}

float idX(uint64_t id) {
  for (const auto &w : others)
    if (w.id == id) return (float)w.r.x;
  return 0;
}

int screenAt(float x, float y) {  // the one it's on, or the nearest; -1: none
  int best = -1;
  float far = 1e9f;
  for (size_t i = 0; i < screens.size(); i++) {
    const SDL_Rect &s = screens[i];
    const float dx = std::max(std::max(s.x - x, x - (s.x + s.w)), 0.0f), dy = std::max(std::max(s.y - y, y - (s.y + s.h)), 0.0f);
    if (dx + dy < far) far = dx + dy, best = (int)i;
  }
  return best;
}

const Top &floorAt(float x, float y) {
  static const Top none{0, 0, 640, 480};
  const int i = screenAt(x, y - 1);
  return i < 0 ? none : floors[i];
}

const uint8_t HEART_PX[5] = {0b01010, 0b11111, 0b11111, 0b01110, 0b00100};

void setSize(int s) {
  px = std::max(2, std::min(8, s));
  bs = std::max(1, px * 2 / 3);
  W = std::max(PW * px + 30 * px, BUBBLE_W * bs);
  H = (PH + HEAD) * px;
}

struct Pal {
  int skin = -1;                         // who it is
  SDL_Window *win = nullptr;
  SDL_Renderer *ren = nullptr;
  SDL_Texture *palTex = nullptr, *bubbleTex = nullptr;
  TFT_eSprite *bubble = nullptr;

  Mode mode = FALL;
  float fx = 0, fy = 0, vx = 0, vy = 0;  // the middle of its feet
  uint64_t on_ = 0;                      // what it stands on
  float onX = 0;                         // and where that was, to go along when it's moved
  Act act = ACT_IDLE;
  int frame = 0, dir = 1;
  bool once = false;
  uint64_t frameAt = 0, until = 0, lastClick = 0, floatFrom = 0, popAt = 0, nextChat = 0;
  float goalX = 0;
  bool going = false, hopOff = false;    // walking to goalX; then over the edge
  Top to{};                              // where the balloon takes it
  std::string words;
  uint64_t sayFrom = 0, sayUntil = 0;
  bool pressed = false, hidden = false;
  float pressX = 0, pressY = 0, lastMX = 0, lastMY = 0;
  uint64_t lastMAt = 0;
  std::string shotPath, drawn;           // a picture to save; and what it looked like when it was last drawn
  struct Heart {
    float x, y;
    uint64_t born;
  };
  std::vector<Heart> hearts_;
  float left0 = 0, top0 = 0;             // the window's corner
  std::vector<SDL_Rect> shape;           // the parts of its window with something in them


  void play(Act a, uint64_t now, uint64_t ms, bool one = false) {
    act = a;
    frame = 0;
    frameAt = now;
    until = now + ms;
    once = one;
    going = false;
  }

  void land(const Top &t, uint64_t now) {
    const bool hard = vy > 1100;
    mode = GROUND;
    on_ = t.id;
    onX = idX(t.id);
    fy = t.y;
    vx = vy = 0;
    if (hard && cfg.talk && SDL_rand(3) == 0) {
      static const char *const OOF[] = {"Oof!", "Whee!", "Again!", "Ta-da!"};
      say(OOF[SDL_rand(4)], 2200, 200);
    }
    play(hard ? ACT_HAPPY : ACT_IDLE, now, hard ? 1500 : 900, hard);
  }

  void drop(uint64_t now, float x = 0, float y = 0) {
    mode = FALL;
    vx = x;
    vy = y;
    on_ = 0;
    play(ACT_WALK, now, 60000);
  }

  void floatTo(const Top &t, uint64_t now) {
    mode = FLOAT;
    to = t;
    goalX = t.x0 + half() + SDL_randf() * std::max(0.0f, t.x1 - t.x0 - 2 * half());
    floatFrom = now;
    play(ACT_HAPPY, now, 600000);
  }

  void walkTo(float x, uint64_t now) {
    play(ACT_WALK, now, 60000);
    goalX = x;
    going = true;
    hopOff = false;
    dir = x < fx ? -1 : 1;
  }

  void somethingElse(uint64_t now, bool night, bool letter) {
    const Top *t = under(on_, fx);
    if (!t) return;
    if (night) return play(ACT_SLEEP, now, 60000);
    if (cfg.talk && now >= nextChat) {
      nextChat = now + (6 + SDL_rand(14)) * 60000ull;
      say(talkLine(letter ? TK_LETTER : TK_RANDOM), 5000, 300);
    }
    const int r = SDL_rand(100);
    const float a = t->x0 + half(), b = std::max(a, t->x1 - half());
    if (const float push = crowded()) {  // on top of another one: a step apart
      walkTo(std::max(a, std::min(b, fx + push)), now);
    } else if (r < 46) {
      walkTo(a + SDL_randf() * (b - a), now);
    } else if (r < 60 && tops.size() > 1) {  // somewhere else
      const Top &u = tops[SDL_rand((int)tops.size())];
      if (u.id == t->id) return play(ACT_LOOK, now, 2500);
      if (u.y > t->y + 20 && on_ != floorAt(fx, fy).id) {  // down: off whichever end is nearer
        const bool left = fx - t->x0 < t->x1 - fx;
        walkTo(left ? t->x0 - 4 : t->x1 + 4, now);
        hopOff = true;
      } else {
        floatTo(u, now);
      }
    } else if (r < 72) {
      play(ACT_LOOK, now, 2500);
    } else if (r < 77) {
      play(ACT_WAVE, now, 2000, true);
    } else if (r < 81) {
      play(ACT_HAPPY, now, 2000, true);
    } else {
      play(ACT_IDLE, now, 2500 + SDL_rand(5000));
    }
  }

  // ---- drawing ----

  void drawPal() {  // the board draws a pet at two screen pixels to one of its own: every other one, then
    const int w = skinW(), h = skinH();
    std::vector<uint16_t> a((size_t)w * h, 0x0000), b((size_t)w * h, 0xFFFF);
    const int f = std::max(0, std::min(frame, skinFrames(skin, act) - 1));
    const bool flip = dir < 0 && (act == ACT_WALK || act == ACT_CARRY);
    skinDraw(skin, act, f, flip, a.data(), w, h, 0, 0);
    skinDraw(skin, act, f, flip, b.data(), w, h, 0, 0);
    std::vector<uint8_t> o((size_t)PW * PH * 4, 0);
    for (int y = 0; y < PH; y++)
      for (int x = 0; x < PW; x++) {
        const size_t i = (size_t)(y * PET_SCALE) * w + x * PET_SCALE;
        if (a[i] == 0x0000 && b[i] == 0xFFFF) continue;  // drawn on neither: see-through
        const uint16_t c = (uint16_t)((a[i] >> 8) | (a[i] << 8));
        uint8_t *p = &o[(size_t)(y * PW + x) * 4];
        p[0] = (uint8_t)(((c >> 11) & 31) * 255 / 31), p[1] = (uint8_t)(((c >> 5) & 63) * 255 / 63), p[2] = (uint8_t)((c & 31) * 255 / 31), p[3] = 255;
      }
    SDL_UpdateTexture(palTex, nullptr, o.data(), PW * 4);
  }

  void box(float x, float y, float w, float h, uint32_t rgb, uint8_t a = 255) {  // in art pixels
    SDL_SetRenderDrawColor(ren, rgb >> 16, rgb >> 8 & 255, rgb & 255, a);
    const SDL_FRect r{x * px, y * px, w * px, h * px};
    SDL_RenderFillRect(ren, &r);
  }

  void drawBalloon(float x, float y) {  // its knot is at x, y
    static const uint8_t HALF[BH] = {2, 4, 5, 5, 6, 6, 6, 6, 6, 5, 5, 4, 3, 2, 1, 1};
    for (int i = 0; i < BH; i++) {
      const float top = y - BH + i;
      box(x - HALF[i], top, HALF[i] * 2 + 1.0f, 1, 0x3a2030);
      if (i && i < BH - 1 && HALF[i] > 1) box(x - HALF[i] + 1, top, HALF[i] * 2 - 1.0f, 1, 0xff5f8f);
    }
    box(x - 3, y - BH + 3, 2, 4, 0xffb3cc);
  }

  // Two lines at most, in a bubble as wide as it needs.
  int bubbleW = 0, bubbleH = 0;
  void makeBubble() {
    std::string s = words, l2;
    if (s.size() > 28) {
      size_t cut = s.rfind(' ', 28);
      if (cut == std::string::npos || cut < 8) cut = 28;
      l2 = s.substr(s[cut] == ' ' ? cut + 1 : cut);
      s = s.substr(0, cut);
    }
    constexpr uint16_t CLEAR = 0xF81F, INK = 0x2926, PAPER = 0xFFFE;
    bubble->fillScreen(CLEAR);
    bubble->setTextSize(1);
    bubble->setTextColor(INK);
    bubbleW = std::min(BUBBLE_W, (int)std::max(bubble->textWidth(s.c_str()), bubble->textWidth(l2.c_str())) + 9);
    bubbleH = l2.empty() ? 14 : 23;
    bubble->fillRoundRect(0, 0, bubbleW, bubbleH, 4, PAPER);
    bubble->drawRoundRect(0, 0, bubbleW, bubbleH, 4, INK);
    bubble->setCursor(5, 4);
    bubble->print(s.c_str());
    bubble->setCursor(5, 13);
    bubble->print(l2.c_str());
    const uint16_t *src = (const uint16_t *)bubble->getPointer();
    std::vector<uint8_t> o((size_t)BUBBLE_W * BUBBLE_H * 4, 0);
    for (int i = 0; i < BUBBLE_W * BUBBLE_H; i++) {
      const uint16_t c = (uint16_t)((src[i] >> 8) | (src[i] << 8));
      if (c == CLEAR) continue;
      o[i * 4] = (uint8_t)(((c >> 11) & 31) * 255 / 31), o[i * 4 + 1] = (uint8_t)(((c >> 5) & 63) * 255 / 63), o[i * 4 + 2] = (uint8_t)((c & 31) * 255 / 31), o[i * 4 + 3] = 255;
    }
    SDL_UpdateTexture(bubbleTex, nullptr, o.data(), BUBBLE_W * 4);
  }

  // Clicks anywhere else go to what's behind, and nothing shows there.
  void setShape(const std::vector<SDL_Rect> &rects) {
  #if defined(_WIN32)  // its exact outline: see-through windows don't work with every graphics card there
    SDL_Surface *px = SDL_RenderReadPixels(ren, nullptr);
    if (px) SDL_SetWindowShape(win, px);
    SDL_DestroySurface(px);
    return;
  #endif
    auto same = [&] {
      if (rects.size() != shape.size()) return false;
      for (size_t i = 0; i < rects.size(); i++)
        if (memcmp(&rects[i], &shape[i], sizeof rects[i])) return false;
      return true;
    };
    if (same()) return;
    shape = rects;
    SDL_Surface *s = SDL_CreateSurface(W, H, SDL_PIXELFORMAT_RGBA32);
    if (!s) return;
    SDL_FillSurfaceRects(s, rects.data(), (int)rects.size(), SDL_MapSurfaceRGBA(s, 255, 255, 255, 255));
    SDL_SetWindowShape(win, s);
    SDL_DestroySurface(s);
  }

  void draw(uint64_t now) {
    const bool talking = is(sayFrom, now) && now < sayUntil && mode != FLOAT, popping = popAt && now - popAt < 260;
    char key[160];
    snprintf(key, sizeof key, "%d %d %d %d %d %d %d %d %d ", skin, (int)act, frame, dir, px, (int)(fx - left0), (int)(fy - top0), popping, hidden);
    std::string k = key + (talking ? words : std::string());
    if (k == drawn && mode != FLOAT && !popping && hearts_.empty() && shotPath.empty()) return;
    drawn = k;
    const float mid = roundf(fx - left0), foot = roundf(fy - top0), left = mid - PW * px / 2.0f, top = foot - PH * px;
    std::vector<SDL_Rect> rects{{(int)left, (int)top, PW * px, PH * px}};
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 0);
    SDL_RenderClear(ren);
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    const float mx = mid / px, my = top / px;  // its top middle, in art pixels
    if (mode == FLOAT) {
      const float sway = sinf((now - floatFrom) / 700.0f) * 2;
      for (int i = 0; i < STRING + 8; i++) box(mx + 9 + sway * (1 - i / (STRING + 8.0f)), my - STRING + i, 1, 1, 0xd8d0e0);
      drawBalloon(mx + 9 + sway, my - STRING);
      rects.push_back({(int)mid, (int)top - (STRING + BH) * px, 19 * px, (STRING + BH) * px});
    } else if (popping) {
      const float d = 3 + (now - popAt) / 50.0f;
      for (int i = 0; i < 8; i++) box(mx + 9 + cosf(i * 0.785f) * d, my - STRING - BH / 2 + sinf(i * 0.785f) * d, 1, 1, 0xff5f8f);
      rects.push_back({(int)mid, (int)top - HEAD * px, 19 * px, HEAD * px});
    }
    drawPal();
    const SDL_FRect pal{left, top, (float)PW * px, (float)PH * px};
    SDL_RenderTexture(ren, palTex, nullptr, &pal);
    for (const Heart &h : hearts_) {
      if (now < h.born) continue;
      const float age = (now - h.born) / 1000.0f;
      for (int y = 0; y < 5; y++)
        for (int x = 0; x < 5; x++)
          if (HEART_PX[y] >> (4 - x) & 1) box(mx + h.x + x, my + h.y - age * 14 + y, 1, 1, 0xff60a0, (uint8_t)(255 * std::max(0.0f, 1 - age / 1.2f)));
    }
    if (!hearts_.empty()) rects.push_back({(int)left, std::max(0, (int)top - 14 * px), PW * px, 14 * px});
    hearts_.erase(std::remove_if(hearts_.begin(), hearts_.end(), [&](const Heart &h) { return now > h.born + 1200; }), hearts_.end());
    if (talking) {
      const PetPoints p = skinPoints(skin, act, frame, false);
      const float bh = (float)bubbleH * bs, bw = (float)bubbleW * bs, by = std::max(0.0f, top + p.headY * px - bh - 5.0f * bs);
      const float bx = std::max(0.0f, std::min(mid - bw / 2, W - bw)), tail = std::max(bx + 8 * bs, std::min(mid, bx + bw - 8 * bs));
      const SDL_FRect s{0, 0, (float)bubbleW, (float)bubbleH}, d{bx, by, bw, bh};
      SDL_RenderTexture(ren, bubbleTex, &s, &d);
      rects.push_back({(int)bx, (int)by, (int)bw, (int)bh + 4 * bs});
      for (int i = 0; i < 4; i++) {  // the tail
        const float w = (float)(7 - i * 2);
        SDL_SetRenderDrawColor(ren, 0x29, 0x24, 0x31, 255);
        const SDL_FRect o{tail - (w / 2 + 1) * bs, by + bh - bs + i * bs, (w + 2) * bs, (float)bs};
        SDL_RenderFillRect(ren, &o);
        if (w <= 1) continue;
        SDL_SetRenderDrawColor(ren, 255, 253, 247, 255);
        const SDL_FRect in{tail - w / 2 * bs, by + bh - bs + i * bs, w * bs, (float)bs};
        SDL_RenderFillRect(ren, &in);
      }
    }
    if (!shotPath.empty()) {
      printf("desk: %s\n", windowPng(ren, shotPath) ? "saved" : SDL_GetError());
      fflush(stdout);
      shotPath.clear();
    }
    setShape(rects);
    SDL_RenderPresent(ren);
  }

  void place() {  // all of the window on the screen: not every system puts one half off it
    left0 = fx - W / 2.0f, top0 = fy - H;
    const int i = screenAt(fx, fy - 1);
    if (i >= 0) {
      const SDL_Rect &s = screens[i];
      left0 = std::max((float)s.x, std::min(left0, (float)(s.x + s.w - W)));
      top0 = std::max((float)s.y, std::min(top0, (float)(s.y + s.h - H)));
    }
    left0 = roundf(left0), top0 = roundf(top0);
    int x, y;
    if (!SDL_GetWindowPosition(win, &x, &y) || x != (int)left0 || y != (int)top0) SDL_SetWindowPosition(win, (int)left0, (int)top0);
  }

  // A game or a film over the whole screen it's on: not in front of that.
  void lookHidden() {
    hidden = false;
    for (const SDL_Rect &all : fulls)
      if (fx >= all.x && fx < all.x + all.w && fy - 1 >= all.y && fy - 1 < all.y + all.h)
        for (const auto &w : others) {
          SDL_Rect both;
          if (!SDL_GetRectIntersection(&w.r, &all, &both) || both.w < all.w / 8) continue;
          hidden = both.w == all.w && both.h == all.h;  // the frontmost one there
          break;
        }
  }

  void update(uint64_t now, float dt, bool night, bool letter, bool looked) {
    if (looked) {
      lookHidden();
      const bool isHidden = SDL_GetWindowFlags(win) & SDL_WINDOW_HIDDEN;
      if (hidden && !isHidden) SDL_HideWindow(win);
      if (!hidden && isHidden) SDL_ShowWindow(win);
    }
    // Next picture.
    const int frames = std::max(1, skinFrames(skin, act));
    uint16_t ms = skinMs(skin, act, std::min(frame, frames - 1));
    if (act == ACT_LOOK) ms = 600;
    if (ms && now - frameAt >= ms) {
      frameAt = now;
      if (++frame >= frames) {
        if (once) until = now;
        frame = act == ACT_LOOK ? SDL_rand(frames) : 0;
      }
    }
    const float speed = 18.0f * px * 0.7f;
    switch (mode) {
      case GROUND: {
        for (const auto &w : others)
          if (w.id == on_) {  // the window was moved, and the pal goes along
            fx += w.r.x - onX;
            onX = (float)w.r.x;
            fy = (float)w.r.y;
          }
        const Top *t = under(on_, fx);
        if (!t) {  // closed, put away, or behind another one
          drop(now);
          break;
        }
        fy = t->y;
        if (going) {
          dir = goalX < fx ? -1 : 1;
          fx += dir * speed * dt;
          if ((goalX - fx) * dir <= 0) {
            going = false;
            if (hopOff) {
              fx = goalX;
              drop(now, dir * 90.0f * px / 3, -220.0f);
              break;
            }
            play(ACT_IDLE, now, 1200 + SDL_rand(3000));
          }
        } else if (night && act != ACT_SLEEP && act != ACT_PETTED && act != ACT_HAPPY) {
          until = now;
        } else if (!night && act == ACT_SLEEP) {
          play(ACT_WAKE, now, 3000, true);
        }
        if (!going && now >= until) somethingElse(now, night, letter);
        if (going && letter && act == ACT_WALK) act = ACT_CARRY;
        break;
      }
      case FALL: {
        vy = std::min(vy + 2000 * dt, 2200.0f);
        const float was = fy;
        fx += vx * dt;
        fy += vy * dt;
        const Top &ground = floorAt(fx, was);
        if (fx < ground.x0 + half()) fx = ground.x0 + half(), vx = fabsf(vx) * 0.5f;
        if (fx > ground.x1 - half()) fx = ground.x1 - half(), vx = -fabsf(vx) * 0.5f;
        if (vy > 0) {
          const Top *hit = nullptr;
          for (const Top &t : tops)
            if (fx >= t.x0 && fx <= t.x1 && was <= t.y + 1 && fy >= t.y && (!hit || t.y < hit->y)) hit = &t;
          if (!hit && fy >= ground.y) hit = &ground;
          if (hit) land(*hit, now);
        }
        break;
      }
      case FLOAT: {
        const Top *t = under(to.id, goalX);
        if (!t) {  // it's gone, or moved away
          popAt = now;
          drop(now);
          break;
        }
        to = *t;
        const float above = to.y - 10.0f * px, up = 42.0f * px * dt;
        const bool over = fabsf(goalX - fx) < half();
        if (over && fy <= to.y && fy + up >= to.y) {
          popAt = now;
          land(to, now);
          play(ACT_HAPPY, now, 1500, true);
          break;
        }
        if (fy > above + 4 && !(over && fy <= to.y)) fy -= up;
        else if (over) fy += up * 0.8f;
        if (fy <= above + 40.0f * px) fx += (goalX < fx ? -1 : 1) * std::min(fabsf(goalX - fx), speed * 1.3f * dt);
        break;
      }
      case HELD: break;
    }
    if (!hidden) {
      place();
      draw(now);
    }
  }

  roam::Did event(const SDL_Event &e) {
    using namespace roam;
    if (!win) return NOTHING;
    const uint64_t now = SDL_GetTicks();
    const SDL_WindowID me = SDL_GetWindowID(win);
    if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.windowID == me) {
      if (e.button.button != SDL_BUTTON_LEFT) return NOTHING;
      pressed = true;
      SDL_GetGlobalMouseState(&pressX, &pressY);
      lastMX = pressX, lastMY = pressY, lastMAt = now;
      vx = vy = 0;
      SDL_CaptureMouse(true);
      return NOTHING;
    }
    // When the button comes up: its window can't go away while one is down.
    if (e.type == SDL_EVENT_MOUSE_BUTTON_UP && e.button.button == SDL_BUTTON_RIGHT && e.button.windowID == me) return GO_HOME;
    if (e.type == SDL_EVENT_MOUSE_WHEEL && e.wheel.windowID == me && e.wheel.y != 0) {
      wheel = e.wheel.y > 0 ? 1 : -1;  // every pal's size: roam::event does it
      return SIZED;
    }
    if (e.type == SDL_EVENT_MOUSE_MOTION && pressed) {
      float mx, my;
      SDL_GetGlobalMouseState(&mx, &my);
      if (mode != HELD && fabsf(mx - pressX) + fabsf(my - pressY) > 8) {
        mode = HELD;
        play(ACT_SHIVER, now, 600000);
      }
      if (mode == HELD) {  // by the scruff of its neck
        fx = mx;
        fy = my + (PH - 14) * px;
        const float t = std::max(1.0f, (float)(now - lastMAt)) / 1000;
        if (t > 0.012f) {
          vx = vx * 0.5f + (mx - lastMX) / t * 0.5f;
          vy = vy * 0.5f + (my - lastMY) / t * 0.5f;
          lastMX = mx, lastMY = my, lastMAt = now;
        }
      }
      return NOTHING;
    }
    if (e.type == SDL_EVENT_MOUSE_BUTTON_UP && e.button.button == SDL_BUTTON_LEFT && pressed) {
      pressed = false;
      SDL_CaptureMouse(false);
      if (mode == HELD) {  // dropped, or thrown
        const bool still = now - lastMAt > 80;
        drop(now, still ? 0 : std::max(-900.0f, std::min(900.0f, vx)), still ? 0 : std::max(-1100.0f, std::min(900.0f, vy)));
        return NOTHING;
      }
      if (now - lastClick < 400) {
        lastClick = 0;
        return OPEN;
      }
      lastClick = now;
      if (mode == GROUND) play(SDL_rand(2) ? ACT_PETTED : ACT_HAPPY, now, 1800, true);
      if (mode == FLOAT) popAt = now, drop(now);
      hearts();
      return PETTED;
    }
    return NOTHING;
  }


  // How far to step aside, if another pal stands where this one does (0: it has room).
  float crowded();

  void say(const char *s, uint32_t ms, uint32_t delay) {
    if (!win || !s || !s[0]) return;
    words = s;
    sayFrom = SDL_GetTicks() + delay + 1;
    sayUntil = sayFrom + ms;
    makeBubble();
  }

  void hearts() {
    const uint64_t now = SDL_GetTicks();
    for (int i = 0; i < 3; i++) hearts_.push_back({(float)(SDL_rand(16) - 10), (float)(4 + SDL_rand(6)), now + (uint64_t)i * 180});
  }

  void resized() {  // setSize() changed the numbers
    shape.clear();
    drawn.clear();
    if (win) SDL_SetWindowSize(win, W, H);
    if (win && sayUntil > SDL_GetTicks()) makeBubble();
  }

  // Out of the clock's window (or the middle of that screen), as the k-th one.
  bool open(SDL_Window *from, int who, int k) {
    skin = who;
    SDL_DisplayID d = from ? SDL_GetDisplayForWindow(from) : 0;
    if (!d) d = SDL_GetPrimaryDisplay();
    SDL_Rect u{0, 0, 1920, 1080};
    SDL_GetDisplayUsableBounds(d, &u);
    win = SDL_CreateWindow("Desk Pal", W, H,
                           SDL_WINDOW_BORDERLESS | SDL_WINDOW_TRANSPARENT | SDL_WINDOW_ALWAYS_ON_TOP | SDL_WINDOW_UTILITY | SDL_WINDOW_NOT_FOCUSABLE | SDL_WINDOW_HIDDEN);
  #if defined(_WIN32)
    ren = win ? SDL_CreateRenderer(win, "software") : nullptr;
  #else
    ren = win ? SDL_CreateRenderer(win, nullptr) : nullptr;
  #endif
    palTex = ren ? SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, PW, PH) : nullptr;
    bubbleTex = ren ? SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, BUBBLE_W, BUBBLE_H) : nullptr;
    if (!palTex || !bubbleTex) {
      SDL_Log("roam: %s", SDL_GetError());
      close();
      return false;
    }
    SDL_SetTextureScaleMode(palTex, SDL_SCALEMODE_NEAREST);
    SDL_SetTextureScaleMode(bubbleTex, SDL_SCALEMODE_NEAREST);
    bubble = new TFT_eSprite(&tft);
    bubble->setColorDepth(16);
    bubble->createSprite(BUBBLE_W, BUBBLE_H);
    bubble->setTextWrap(false, false);
    const uint64_t now = SDL_GetTicks();
    int wx = u.x + u.w / 2, wy = u.y + u.h / 2, ww = 0, wh = 0;
    if (from && !(SDL_GetWindowFlags(from) & SDL_WINDOW_HIDDEN)) SDL_GetWindowPosition(from, &wx, &wy), SDL_GetWindowSize(from, &ww, &wh);
    fx = (float)(wx + ww / 2);  // out over the bottom of the clock
    fy = (float)(wy + wh);
    static const float OUT[] = {1, -1.6f, 2.2f};  // each one a different way
    drop(now, (k ? OUT[k % 3] : (SDL_rand(2) ? 1.0f : -1.0f)) * 60.0f * px / 3, -260 - 40.0f * k);
    nextChat = now + (3 + SDL_rand(6) + 2 * k) * 60000ull;
    place();
    draw(now);
    SDL_ShowWindow(win);
    place();
    return true;
  }

  void close() {
    if (pressed) SDL_CaptureMouse(false);
    delete bubble;
    bubble = nullptr;
    if (palTex) SDL_DestroyTexture(palTex);
    if (bubbleTex) SDL_DestroyTexture(bubbleTex);
    if (ren) SDL_DestroyRenderer(ren);
    if (win) SDL_DestroyWindow(win);
    palTex = bubbleTex = nullptr;
    ren = nullptr;
    win = nullptr;
    skin = -1;
    pressed = false;
    shape.clear();
    hearts_.clear();
    drawn.clear();
    sayFrom = sayUntil = popAt = 0;
  }
};

Pal pals[roam::MAX];

float Pal::crowded() {
  for (const Pal &o : pals)
    if (&o != this && o.win && o.mode == GROUND && o.on_ == on_ && fabsf(o.fx - fx) < 20.0f * px)
      return (fx >= o.fx ? 1 : -1) * 34.0f * px;
  return 0;
}

Pal *first() {
  for (Pal &p : pals)
    if (p.win) return &p;
  return nullptr;
}

// Who's out: the pal, and as many of the ones it lives with as she wants out with it.
int wanted(int out[roam::MAX]) {
  int n = 0, m[2];
  out[n++] = petSkin();
  for (int k = 0, c = mateOutList(m); k < c && n < roam::MAX; k++) out[n++] = m[k];
  return n;
}

// The windows match who's out: a new one comes out of the clock, and one that isn't out any more goes.
void sync() {
  int want[roam::MAX];
  const int n = wanted(want);
  for (Pal &p : pals) {
    if (!p.win) continue;
    bool still = false;
    for (int k = 0; k < n; k++) still |= want[k] == p.skin;
    if (still) continue;
    bool taken = false;  // she switched pals: the same one on the desktop, as the new one
    for (int k = 0; k < n && !taken; k++) {
      bool has = false;
      for (const Pal &o : pals) has |= o.win && o.skin == want[k];
      if (!has) p.skin = want[k], p.drawn.clear(), taken = true;
    }
    if (!taken) p.close();
  }
  for (int k = 0; k < n; k++) {
    bool has = false;
    for (const Pal &o : pals) has |= o.win && o.skin == want[k];
    if (has) continue;
    for (Pal &p : pals)
      if (!p.win) {
        p.open(clock_, want[k], k);
        break;
      }
  }
}

}  // namespace

int roam::clockTop = 0;
bool roam::on() { return first(); }
int roam::size() { return px; }
int roam::count() {
  int n = 0;
  for (const Pal &p : pals) n += p.win != nullptr;
  return n;
}

bool roam::start(SDL_Window *from, int s) {
  if (first()) return true;
  clock_ = from;
  SDL_DisplayID d = from ? SDL_GetDisplayForWindow(from) : 0;
  if (!d) d = SDL_GetPrimaryDisplay();
  SDL_Rect u{0, 0, 1920, 1080};
  SDL_GetDisplayUsableBounds(d, &u);
  setSize(s ? s : (u.h + 180) / 360);
  wins::start();
  findTops();
  if (!pals[0].open(from, petSkin(), 0)) {
    wins::stop();
    return false;
  }
  sync();
  return true;
}

void roam::stop() {
  if (first()) wins::stop();
  for (Pal &p : pals) p.close();
}

void roam::say(const char *s, uint32_t ms, uint32_t delay) {
  for (Pal &p : pals)  // the pal itself, not one of the others
    if (p.win && p.skin == petSkin()) return p.say(s, ms, delay);
  if (Pal *p = first()) p->say(s, ms, delay);
}

void roam::redraw() {
  for (Pal &p : pals) p.drawn.clear();
}

void roam::hearts() {
  for (Pal &p : pals)
    if (p.win && p.skin == petSkin()) p.hearts();
}

void roam::update(uint64_t now, float dt, bool night, bool letter) {
  if (!first()) return;
  const bool looked = now >= listAt;
  if (looked) {
    listAt = now + 60;
    findTops();
    sync();
  }
  for (Pal &p : pals)
    if (p.win) p.update(now, dt, night, letter && p.skin == petSkin(), looked);
}

roam::Did roam::event(const SDL_Event &e) {
  Did did = NOTHING;
  for (Pal &p : pals) {
    if (!p.win) continue;
    const Did d = p.event(e);
    if (d != NOTHING) did = d;
  }
  if (wheel) {
    setSize(px + wheel);
    wheel = 0;
    for (Pal &p : pals) p.resized();
  }
  return did;
}

std::string roam::state() {
  static const char *const M[] = {"on the ground", "falling", "floating", "held"};
  char s[200];
  if (!first()) return "roam: in";
  std::string o;
  for (const Pal &p : pals) {
    if (!p.win) continue;
    snprintf(s, sizeof s, "%sroam: %s %s at %d,%d (size %d), act %d, %d windows, %d tops%s", o.empty() ? "" : "\n", skinNick(p.skin), M[p.mode], (int)p.fx, (int)p.fy, px,
             (int)p.act, (int)others.size(), (int)tops.size(), p.hidden ? ", hidden" : "");
    o += s;
  }
  const Pal &p = *first();
  for (const Top &t : tops) {
    snprintf(s, sizeof s, "\n  top %d..%d at %d%s", (int)t.x0, (int)t.x1, (int)t.y, t.id == p.on_ ? " <- here" : "");
    o += s;
  }
  return o;
}

void roam::command(const char *c) {  // for the first one; "2 drop X Y": for the second
  int a, b;
  const uint64_t now = SDL_GetTicks();
  Pal *q = first();
  if (c[0] >= '1' && c[0] <= '3' && c[1] == ' ') {
    q = pals[c[0] - '1'].win ? &pals[c[0] - '1'] : nullptr;
    c += 2;
  }
  if (!q) return;
  Pal &p = *q;
  if (sscanf(c, "drop %d %d", &a, &b) == 2) {
    p.fx = (float)a, p.fy = (float)b;
    p.drop(now);
  } else if (!strcmp(c, "up")) {  // a balloon to the highest one
    const Top *best = nullptr;
    for (const Top &t : tops)
      if (!best || t.y < best->y) best = &t;
    if (best) p.floatTo(*best, now);
  } else if (!strcmp(c, "jump")) {
    if (const Top *t = under(p.on_, p.fx)) p.walkTo(t->x1 + 4, now), p.hopOff = true;
  } else if (!strncmp(c, "say ", 4)) {
    p.say(c + 4, 4000, 0);
  } else if (sscanf(c, "walk %d", &a) == 1) {
    p.walkTo((float)a, now);
  }
}

bool roam::shot(const std::string &path) {  // all of them: FILE.png, FILE-2.png, FILE-3.png
  int n = 0;
  for (Pal &p : pals) {
    if (!p.win) continue;
    const size_t dot = path.rfind('.');
    p.shotPath = n ? path.substr(0, dot) + "-" + std::to_string(n + 1) + (dot == std::string::npos ? "" : path.substr(dot)) : path;
    n++;
  }
  return n;
}
