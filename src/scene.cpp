#include "scene.h"

#include <Arduino.h>
#include <math.h>
#include <string.h>
#include "art.h"
#include "pack.h"
#include "mate.h"
#include "pet.h"
#include "theme.h"
#include "skyline.h"
#define ROOMS_DATA
#include "rooms.h"

Wx wxKind(int code) {
  if (code < 0) return WX_UNKNOWN;
  if (code == 0) return WX_CLEAR;
  if (code <= 2) return WX_PARTLY;
  if (code == 3) return WX_CLOUDY;
  if (code == 45 || code == 48) return WX_FOG;
  if ((code >= 71 && code <= 77) || code == 85 || code == 86) return WX_SNOW;
  if (code >= 95) return WX_STORM;
  if (code >= 51) return WX_RAIN;
  return WX_CLOUDY;
}

namespace {

struct C3 {
  float r, g, b;
};
C3 mix(C3 a, C3 b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
float sqr(float a) { return a * a; }
uint16_t pack(C3 c) {  // byte-swapped RGB565, the way the sprite stores it
  const int r = constrain((int)c.r, 0, 255), g = constrain((int)c.g, 0, 255), b = constrain((int)c.b, 0, 255);
  return swap16(rgb(r, g, b));
}

// The sky at key moments of the day: top, upper middle, lower middle, horizon.
struct Key {
  float night, warm;
  C3 s[4];
};
const Key NIGHT = {1.0f, 0.0f, {{12, 10, 34}, {22, 18, 52}, {36, 26, 70}, {54, 36, 88}}};
const Key DAWN1 = {0.7f, 0.7f, {{30, 26, 80}, {80, 50, 120}, {190, 100, 140}, {250, 160, 130}}};
const Key DAWN2 = {0.2f, 0.8f, {{70, 110, 190}, {130, 150, 210}, {240, 170, 150}, {255, 200, 140}}};
const Key DAY = {0.0f, 0.0f, {{56, 120, 214}, {88, 156, 232}, {128, 190, 244}, {178, 218, 250}}};
const Key GOLDEN = {0.0f, 0.5f, {{70, 110, 200}, {130, 150, 210}, {240, 190, 150}, {255, 210, 140}}};
const Key SUNSET = {0.25f, 1.0f, {{60, 50, 130}, {150, 70, 140}, {250, 120, 100}, {255, 170, 90}}};
const Key DUSK = {0.65f, 0.5f, {{26, 22, 74}, {60, 36, 104}, {120, 56, 120}, {190, 90, 120}}};

constexpr int LW = SCREEN_W / 2, HORIZON = 112, GRASS = 113;
constexpr int BAND_LY = BAND_Y / 2, BAND_LH = BAND_H / 2;
constexpr int NBANDS = 16;
const uint8_t BAYER[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

SkyInfo info;
Wx wx = WX_UNKNOWN;
float nightF = 1, warmF = 0;
C3 stops[4], bandC[NBANDS];
uint16_t bandPx[NBANDS], starPx[4], cls[S_COUNT], winLit, winDark, beamPx, fogPx;

// The city on the skyline: Las Vegas (with the Sphere, the fountains and the sign) or another one.
// Both come from the asset pack (pack.h); another city can recolor skyline classes and add petals
// or sparkle. Without a pack (the built-in one) there are no buildings: skyData is nullptr.
const uint8_t *skyData = nullptr;
bool vegas = true;
int cityIdx = -1;
uint8_t beamX = BEAM_X, beamY = BEAM_Y;
uint16_t cityFlags = 0;
uint16_t grassTop, grassPx, grassDark, cloudL, cloudS, sunCore, sunRim, moonLit, moonDark;
C3 sunRimC;
bool starsOn, beamOn, windowsOn, sunUp, moonUp;
float sunX, sunY, moonX, moonY;

// Indoors: the room's colors for the time of day, lamps glowing at night.
const RoomArt *room = nullptr;
const uint8_t *roomBits = nullptr;  // its pixels, in the pack
C3 roomC[R_COUNT];
uint16_t roomPx[R_COUNT];
C3 lampC = {255, 200, 120};
float lampF = 0;
bool rainbowOn = false;
uint16_t seasonPx[4];
int nSeasonPx = 0, seasonMod = 1;

uint8_t roomClass(int lx, int ly) {
  if (!room || lx < 0 || lx >= ROOM_W || ly < 0 || ly >= ROOM_H) return R_T;
  const uint8_t b = roomBits[(ly * ROOM_W + lx) >> 1];
  return (lx & 1) ? (b & 15) : (b >> 4);
}

struct Cloud {
  float x, y, s;
};
Cloud clouds[8];
int nClouds = 0;
uint16_t *bandBg = nullptr;  // the band's still background, LW x BAND_LH logical pixels

uint32_t hash2(int x, int y) {
  uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + (uint32_t)info.seed * 2246822519u;
  h = (h ^ (h >> 13)) * 1274126177u;
  return h ^ (h >> 16);
}
uint32_t hashXY(int x, int y) {  // the same every day (stars, lit windows)
  uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
  h = (h ^ (h >> 13)) * 1274126177u;
  return h ^ (h >> 16);
}

C3 gradient(float t) {
  static const float at[4] = {0, 0.4f, 0.75f, 1};
  for (int i = 0; i < 3; i++)
    if (t <= at[i + 1]) return mix(stops[i], stops[i + 1], (t - at[i]) / (at[i + 1] - at[i]));
  return stops[3];
}

void paintGrass(int ly, uint16_t *row) {  // grass (or snow), with the season's flowers, leaves or frost
  for (int lx = 0; lx < LW; lx++)
    row[lx] = ly == GRASS ? grassTop : (hashXY(lx, ly) % 7 == 0 ? grassDark : grassPx);
  if (nSeasonPx)
    for (int lx = 0; lx < LW; lx++) {
      const uint32_t h = hashXY(lx * 3 + 7, ly * 5 + 1);
      if (h % seasonMod == 0) row[lx] = seasonPx[(h >> 9) % nSeasonPx];
    }
}

void paintRoom(int ly, uint16_t *row) {
  const float lx0 = room->lampX + 0.5f, ly0 = room->lampY + 0.5f;
  for (int lx = 0; lx < LW; lx++) {
    const uint8_t k = roomClass(lx, ly);
    if (k == R_T) continue;
    if (lampF > 0 && k != R_LAMP) {  // lamplight on the walls and floor
      const float d2 = sqr(lx + 0.5f - lx0) + sqr(ly + 0.5f - ly0);
      if (d2 < 1600) {
        row[lx] = pack(mix(roomC[k], lampC, lampF * 0.45f * (1 - sqrtf(d2) / 40)));
        continue;
      }
    }
    row[lx] = roomPx[k];
  }
}

void paintSky(int ly, uint16_t *row);

void paintRow(int ly, uint16_t *row) {
  if (ly >= GRASS) paintGrass(ly, row);
  else paintSky(ly, row);
  if (room) paintRoom(ly, row);
}

void paintSky(int ly, uint16_t *row) {
  const float t = (float)ly / HORIZON;
  const float v = t * (NBANDS - 1);
  for (int lx = 0; lx < LW; lx++) {  // banded, dithered sky
    const int b = (int)floorf(v + 0.5f + (BAYER[ly & 3][lx & 3] + 0.5f) / 16.0f - 0.5f);
    row[lx] = bandPx[constrain(b, 0, NBANDS - 1)];
  }
  if (starsOn && ly < 92)
    for (int lx = 0; lx < LW; lx++) {
      const uint32_t h = hashXY(lx, ly);
      if (h % 53 == 0) row[lx] = starPx[(h >> 8) & 3];
    }
  if (sunUp && fabsf(ly + 0.5f - sunY) <= 9) {
    const uint16_t glow = pack(mix(gradient(t), sunRimC, 0.3f));
    for (int lx = max(0, (int)(sunX - 9)); lx <= min(LW - 1, (int)(sunX + 9)); lx++) {
      const float dx = lx + 0.5f - sunX, dy = ly + 0.5f - sunY, d2 = dx * dx + dy * dy;
      if (d2 <= 20) row[lx] = sunCore;
      else if (d2 <= 36) row[lx] = sunRim;
      else if (d2 <= 72 && ((lx + ly) & 1)) row[lx] = glow;
    }
  }
  if (moonUp && fabsf(ly + 0.5f - moonY) <= 5) {
    const float r = 5, k = cosf(2 * PI * info.moon);
    for (int lx = max(0, (int)(moonX - 6)); lx <= min(LW - 1, (int)(moonX + 6)); lx++) {
      const float u = (lx + 0.5f - moonX) / r, w = (ly + 0.5f - moonY) / r;
      if (u * u + w * w > 1) continue;
      const float half = sqrtf(1 - w * w);
      const bool lit = info.moon < 0.5f ? u >= k * half : u <= -k * half;
      row[lx] = lit ? moonLit : moonDark;
    }
  }
  for (int i = 0; i < nClouds; i++) {
    const Cloud &c = clouds[i];
    const float s = c.s;
    if (ly + 0.5f < c.y - 4 * s || ly + 0.5f > c.y + 6 * s) continue;
    const float bx[4] = {0, 4, 8, 11.5f}, by[4] = {3, 1, 2.5f, 4}, br[4] = {3, 4, 3.5f, 2.5f};
    for (int lx = max(0, (int)(c.x - 4 * s)); lx <= min(LW - 1, (int)(c.x + 15 * s)); lx++) {
      for (int b = 0; b < 4; b++) {
        const float dx = lx + 0.5f - (c.x + bx[b] * s), dy = ly + 0.5f - (c.y + by[b] * s);
        if (dx * dx + dy * dy <= br[b] * br[b] * s * s) {
          row[lx] = ly + 0.5f > c.y + 4.2f * s ? cloudS : cloudL;
          break;
        }
      }
    }
  }
  if (rainbowOn && ly >= 66) {  // St. Patrick's: a rainbow ending at a pot of gold
    static const C3 RB[6] = {{150, 90, 230}, {80, 140, 255}, {80, 200, 110}, {255, 220, 70}, {255, 150, 50}, {240, 70, 70}};
    for (int lx = 18; lx < 124; lx++) {  // its right foot ends at the pot of gold (screen x 236)
      const float r = sqrtf(sqr(lx + 0.5f - 71) + sqr(ly + 0.5f - 118));
      if (r >= 44 && r < 50) row[lx] = pack(mix(gradient(t), RB[(int)(r - 44)], 0.6f));
    }
  }
  if (beamOn && beamY && ly < beamY && (ly > 30 || (ly > 16 && (ly & 1)))) row[beamX] = beamPx;  // fades out below the date
  if (skyData && ly >= SKY_Y0 && ly < SKY_Y0 + SKY_ROWS) {
    const uint8_t *src = skyData + (ly - SKY_Y0) * (SKY_W / 2);
    for (int lx = 0; lx < LW; lx++) {
      const uint8_t c = (lx & 1) ? (src[lx >> 1] & 15) : (src[lx >> 1] >> 4);
      if (!c) continue;
      if (c == S_WIN) row[lx] = windowsOn && hashXY(lx, ly) % 5 ? winLit : winDark;
      else row[lx] = cls[c];
    }
  }
  if (wx == WX_FOG && ly > 60 && (ly % 5 < 2))
    for (int lx = 0; lx < LW; lx++)
      if ((lx + ly) % 3) row[lx] = fogPx;
}

// ---- moving parts ----

struct Spark {
  float x, y, vx, vy;
  uint32_t until;
  uint16_t c;
};
Spark sparks[72];
struct Rocket {
  float x, y, top;
  uint16_t c;
  bool on;
};
Rocket rockets[3];
uint32_t nextBurst = 0, nextBolt = 0, boltUntil = 0, lastFx = 0;
int boltX = 0;

struct Drop {
  float x, y, v;
};
Drop drops[40];
bool dropsReady = false;

void resetDrops() {
  for (auto &d : drops) d = {(float)random(-20, SCREEN_W), (float)random(-BAND_H, BAND_H), (float)random(170, 250)};
  dropsReady = true;
}

// The High Roller's rim lights and the Sphere's pixels, found once in the skyline.
struct RimPx {
  uint8_t x, y, a;  // band logical pixel, angle around the hub (0-255)
  bool seen;        // not behind a wall (indoors)
};
RimPx rim[220];
int nRim = 0;
bool rimLit = false;
uint16_t rimPal[3];
int nRimPal = 0;  // 0: a rainbow chases around the rim

struct SphPx {  // one pixel of the Sphere, worked out from where it sits as it's drawn
  uint8_t x, y;  // band logical pixel
  bool seen;
  float u, v, z, lon, lat;
};
struct SphAt {  // what's kept: 3 bytes a pixel instead of 24
  uint8_t x, y;
  bool seen;
};
SphAt sph[400];
int nSph = 0, sphereHeld = -1;

uint16_t hue(int h) {  // 0-255 around the color wheel, soft enough not to glare
  const float f = (h & 255) / 42.5f;
  const int i = (int)f;
  const float t = f - i;
  C3 c;
  switch (i) {
    case 0: c = {255, 90 + 165 * t, 90}; break;
    case 1: c = {255 - 165 * t, 255, 90}; break;
    case 2: c = {90, 255, 90 + 165 * t}; break;
    case 3: c = {90, 255 - 165 * t, 255}; break;
    case 4: c = {90 + 165 * t, 90, 255}; break;
    default: c = {255, 90, 255 - 165 * t}; break;
  }
  return pack(c);
}

// Gold pixels in the band that twinkle (a city with CF_SPARKLE: the Eiffel Tower on the hour).
struct GoldPx {
  uint8_t x, y;
};
GoldPx gold[160];
int nGold = 0;

void findLandmarks() {
  long sx = 0, sy = 0;
  nRim = nSph = nGold = 0;
  if (!skyData) return;
  for (int ly = BAND_LY; ly < SKY_Y0 + SKY_ROWS; ly++) {
    const uint8_t *src = skyData + (ly - SKY_Y0) * (SKY_W / 2);
    for (int lx = 0; lx < LW; lx++) {
      const uint8_t c = (lx & 1) ? (src[lx >> 1] & 15) : (src[lx >> 1] >> 4);
      if (c == S_GOLD && (cityFlags & assets::CF_SPARKLE) && nGold < (int)(sizeof gold / sizeof gold[0]) && hashXY(lx, ly) % 3 == 0)
        gold[nGold++] = {(uint8_t)lx, (uint8_t)(ly - BAND_LY)};
      if (c == S_RIM && nRim < (int)(sizeof rim / sizeof rim[0])) {
        rim[nRim++] = {(uint8_t)lx, (uint8_t)(ly - BAND_LY), 0, true};
        sx += lx;
        sy += ly - BAND_LY;
      }
    }
  }
  if (nRim) {
    const float cx = (float)sx / nRim, cy = (float)sy / nRim;
    for (int i = 0; i < nRim; i++)
      rim[i].a = (uint8_t)((atan2f(rim[i].y - cy, rim[i].x - cx) / (2 * PI) + 1) * 256) & 255;
  }
  if (!vegas) return;  // the Sphere is in Las Vegas only
  for (int ly = (int)(SPHERE_Y - SPHERE_R); ly <= (int)(SPHERE_Y + SPHERE_R); ly++)
    for (int lx = (int)(SPHERE_X - SPHERE_R); lx <= (int)(SPHERE_X + SPHERE_R); lx++) {
      const float u = (lx + 0.5f - SPHERE_X) / SPHERE_R, v = (ly + 0.5f - SPHERE_Y) / SPHERE_R;
      if (u * u + v * v > 1 || nSph >= (int)(sizeof sph / sizeof sph[0])) continue;
      sph[nSph++] = {(uint8_t)lx, (uint8_t)(ly - BAND_LY), true};
    }
}

bool inHeart(float X, float Y) {
  const float a = X * X + Y * Y - 1;
  return a * a * a - X * X * Y * Y * Y <= 0;
}

// One pixel of one Sphere picture, before shading. u and v run -1..1 across the disc.
// Your own soda on the Sphere: src/mine/scene_mine.h (never committed) can define
// MINE_CAN(q, t), returning a C3 for the can's pixels.
#if PERSONAL_BUILD && __has_include("mine/scene_mine.h")
#include "mine/scene_mine.h"
#endif

C3 spherePixel(int img, const SphPx &q, float t) {
  switch (img) {
    case SPH_EYE: {  // looks around, blinks now and then
      const float ph = fmodf(t, 5.5f), lid = ph < 0.3f ? 1 - fabsf(ph - 0.15f) / 0.15f : 0;
      if (fabsf(q.v) > 1 - lid * 1.05f) return {214, 150, 120};
      const float dx = q.u - 0.3f * sinf(t * 0.55f), dy = q.v - 0.16f * sinf(t * 0.4f + 1), d2 = dx * dx + dy * dy;
      if (sqr(dx + 0.13f) + sqr(dy + 0.13f) < 0.008f) return {255, 255, 255};
      if (d2 < 0.03f) return {12, 10, 20};
      if (d2 < 0.19f) {
        C3 c = mix({40, 150, 190}, {26, 84, 140}, sqrtf(d2) / 0.44f);
        return sinf(atan2f(dy, dx) * 9) > 0.6f ? mix(c, {130, 215, 225}, 0.4f) : c;
      }
      const float e = q.u * q.u + q.v * q.v;
      return e > 0.7f ? mix({246, 244, 238}, {235, 175, 170}, (e - 0.7f) * 2.3f) : C3{246, 244, 238};
    }
    case SPH_EARTH: {  // turns
      const float lon = q.lon + t * 0.35f, lat = q.lat;
      if (fabsf(lat) > 1.15f) return {235, 240, 250};
      if (sinf(4 * lon + 2 + t * 0.25f) * sinf(6 * lat + 1) > 0.82f) return {245, 245, 250};
      const float land = sinf(3 * lon) * cosf(2 * lat) + 0.6f * sinf(5 * lon + 1.3f) * sinf(3 * lat + 0.5f) +
                         0.3f * sinf(7 * lon - 2 * lat);
      if (land > 0.45f) return sinf(9 * lon + lat * 4) > 0.55f ? C3{196, 172, 110} : C3{72, 160, 82};
      return {34, 96, 200};
    }
    case SPH_SMILEY: {  // winks
      const C3 ink = {80, 50, 20};
      const bool wink = fmodf(t, 7) < 0.6f;
      for (int s = -1; s <= 1; s += 2) {
        const float ex = q.u - s * 0.32f, ey = q.v + 0.22f;
        if (s > 0 && wink) {
          if (fabsf(ey) < 0.07f && fabsf(ex) < 0.16f) return ink;
        } else if (ex * ex * 4 + ey * ey < 0.06f) {
          return ink;
        }
      }
      const float r = sqrtf(q.u * q.u + sqr(q.v + 0.05f));
      if (r > 0.42f && r < 0.57f && q.v > 0.14f) return ink;
      if (sqr(fabsf(q.u) - 0.6f) + sqr(q.v - 0.2f) < 0.012f) return {255, 150, 110};
      return {255, 212, 50};
    }
    case SPH_MOON: {  // turns, craters and all
      static const float CR[6][3] = {{0, -0.3f, 0.35f}, {1.4f, 0.4f, 0.3f}, {2.6f, -0.6f, 0.25f},
                                     {3.8f, 0.2f, 0.4f}, {5.0f, -0.1f, 0.3f}, {0.9f, -0.9f, 0.2f}};
      for (auto &k : CR) {
        const float dl = fmodf(q.lon + t * 0.25f - k[0] + 7 * PI, 2 * PI) - PI;
        const float d2 = sqr(dl * cosf(q.lat)) + sqr(q.lat - k[1]);
        if (d2 < k[2] * k[2]) return d2 < sqr(k[2] - 0.1f) ? C3{150, 150, 148} : C3{232, 232, 224};
      }
      return {205, 205, 198};
    }
    case SPH_BALL: {  // a spinning basketball
      const float a = t * 0.9f, ca = cosf(a), sa = sinf(a);
      const float x = q.u * ca - q.v * sa, y = q.u * sa + q.v * ca;
      const float c1 = fabsf(sqrtf(sqr(x - 1.2f) + y * y) - 0.8f), c2 = fabsf(sqrtf(sqr(x + 1.2f) + y * y) - 0.8f);
      if (min(min(fabsf(x), fabsf(y)), min(c1, c2)) < 0.055f) return {40, 22, 14};
      return {226, 112, 36};
    }
    case SPH_HEART: {  // beats, with twinkles around it
      const float beat = 1 + 0.1f * powf(fabsf(sinf(t * 3.2f)), 6);
      const float X = q.u * 1.3f / beat, Y = -q.v * 1.3f / beat + 0.3f;
      if (inHeart(X, Y)) return sqr(X + 0.45f) + sqr(Y - 0.45f) < 0.04f ? C3{255, 200, 220} : C3{255, 70, 130};
      return hashXY(q.x, q.y + (int)(t * 2)) % 23 == 0 ? C3{255, 220, 240} : C3{70, 14, 44};
    }
    case SPH_PUMPKIN: {  // a jack-o'-lantern with a flickering candle
      const C3 glow = mix({255, 140, 30}, {255, 236, 120}, 0.75f + 0.25f * sinf(t * 13) * sinf(t * 7.3f));
      for (int s = -1; s <= 1; s += 2)
        if (q.v > -0.42f && q.v < -0.1f && fabsf(q.u - s * 0.33f) < (q.v + 0.42f) * 0.75f) return glow;
      if (q.v > 0.02f && q.v < 0.16f && fabsf(q.u) < (q.v - 0.02f) * 0.7f) return glow;
      if (q.v > 0.24f && q.v < 0.5f && fabsf(q.u) < 0.6f - (q.v - 0.24f) * 0.7f) {
        const bool tooth = (q.v < 0.33f && fmodf((q.u + 1) * 5, 2) < 0.8f) || (q.v > 0.42f && fmodf((q.u + 1.2f) * 5, 2) < 0.8f);
        if (!tooth) return glow;
      }
      return fabsf(sinf(q.lon * 3)) < 0.25f ? C3{196, 86, 16} : C3{240, 128, 30};
    }
    case SPH_ORNAMENT: {  // a turning Christmas bauble
      const float z1 = q.lat - 0.12f * sinf((q.lon + t * 0.5f) * 6);
      if (fabsf(z1) < 0.13f) return {250, 204, 70};
      if (fabsf(fabsf(z1) - 0.5f) < 0.07f) return {250, 250, 250};
      if (fabsf(z1) > 0.85f) return {30, 140, 70};
      return {210, 30, 50};
    }
    case SPH_DISCO: {  // a disco ball
      static const C3 PAL[] = {{255, 90, 170}, {90, 220, 255}, {255, 220, 80}, {190, 110, 255}, {255, 255, 255}};
      const int tx = (int)floorf((q.lon + t * 0.6f) * 1.8f), ty = (int)floorf(q.lat * 1.8f);
      const uint32_t h = hashXY(tx * 7 + 100, ty * 13 + (int)(t * 5));
      return mix(PAL[h % 5], {30, 26, 50}, ((h >> 8) % 3) * 0.3f);
    }
    case SPH_CAN: {  // our soda can, with bubbles
      if (fabsf(q.u) < 0.42f && q.v > -0.62f && q.v < 0.7f) {
        if (q.v < -0.5f || q.v > 0.6f) return {200, 200, 210};
#ifdef MINE_CAN
        return MINE_CAN(q, t);
#else
        return inHeart(q.u * 3.2f, -(q.v - 0.02f) * 3.2f + 0.3f) ? C3{255, 196, 214} : C3{60, 180, 176};
#endif
      }
      for (int k = 0; k < 6; k++) {
        const float bx = (k & 1 ? 0.62f : -0.62f) + 0.08f * sinf(t * 3 + k), by = 1.1f - fmodf(t * 0.5f + k * 0.37f, 2.2f);
        if (sqr(q.u - bx) + sqr(q.v - by) < 0.012f) return {255, 210, 220};
      }
      return {44, 10, 24};
    }
    case SPH_CLOVER: {  // a swaying shamrock
      const float a = 0.25f * sinf(t * 1.3f), ca = cosf(a), sa = sinf(a);
      const float X = q.u * ca - q.v * sa, Y = q.u * sa + q.v * ca;
      for (int k = 0; k < 3; k++) {
        const float ang = -PI / 2 + k * 2 * PI / 3, lx = X - cosf(ang) * 0.34f, ly = Y + 0.12f - sinf(ang) * 0.34f;
        if (lx * lx + ly * ly < 0.1f) return sqr(lx + 0.1f) + sqr(ly + 0.1f) < 0.012f ? C3{150, 235, 140} : C3{40, 160, 70};
      }
      if (fabsf(X - 0.15f * (Y - 0.2f)) < 0.06f && Y > 0.2f && Y < 0.85f) return {30, 110, 50};
      return hashXY(q.x, q.y + (int)(t * 2)) % 19 == 0 ? C3{255, 220, 90} : C3{246, 244, 224};
    }
    case SPH_EGG: {  // a turning Easter egg
      static const C3 P[] = {{255, 170, 200}, {170, 214, 250}, {255, 230, 130}, {180, 236, 200}, {200, 170, 240}};
      const float band = q.lat * 3.2f + 0.18f * sinf((q.lon + t * 0.5f) * 6);
      if (fabsf(band - roundf(band)) < 0.1f) return {255, 255, 255};
      return P[((int)floorf(band) + 10) % 5];
    }
    case SPH_LANTERN: {  // a red paper lantern, glowing
      if (fabsf(q.v) > 0.78f) return {232, 180, 60};
      const float glow = 0.85f + 0.15f * sinf(t * 5) * sinf(t * 3.1f);
      if (fabsf(sinf((q.lon + t * 0.2f) * 5)) < 0.18f) return {150, 20, 30};
      if (fabsf(q.u) < 0.16f && fabsf(q.v) < 0.16f) return {255, 214, 80};
      return {235 * glow, 44 * glow, 40 * glow};
    }
    case SPH_RANGOLI: {  // a turning rangoli
      static const C3 P[] = {{255, 90, 150}, {255, 190, 40}, {60, 200, 120}, {80, 150, 255}, {200, 90, 230}, {255, 250, 240}};
      const float r = sqrtf(q.u * q.u + q.v * q.v), a = atan2f(q.v, q.u) + t * 0.4f;
      if (r < 0.14f) return {255, 230, 120};
      const float k = r * 6 - (cosf(a * 8) * 0.5f + 0.5f) * 0.9f;
      if (fabsf(k - roundf(k)) < 0.1f) return {70, 20, 60};
      return P[((int)floorf(k) + 6) % 6];
    }
    case SPH_HOLI: {  // colors thrown everywhere
      static const C3 P[] = {{255, 60, 150}, {255, 210, 40}, {60, 210, 90}, {60, 140, 255}, {170, 80, 240}, {255, 120, 40}};
      for (int k = 0; k < 6; k++) {
        const float bx = sinf(t * 0.7f + k * 1.7f) * 0.6f, by = cosf(t * 0.5f + k * 2.3f) * 0.6f;
        if (sqr(q.u - bx) + sqr(q.v - by) < 0.12f + 0.04f * sinf(t * 2 + k)) return P[k];
      }
      return {250, 246, 240};
    }
    case SPH_SKULL: {  // a calavera with marigold eyes
      const C3 bone = {248, 244, 236}, ink = {40, 26, 52};
      for (int s = -1; s <= 1; s += 2) {
        const float ex = q.u - s * 0.36f, ey = q.v + 0.1f, d2 = ex * ex + ey * ey;
        if (d2 < 0.03f) return ink;
        if (d2 < 0.075f) return sinf(atan2f(ey, ex) * 6 + t * 2) > 0 ? C3{255, 140, 30} : C3{255, 90, 170};
      }
      if (q.v > 0.14f && q.v < 0.32f && fabsf(q.u) < (q.v - 0.12f) * 0.6f) return ink;
      if (q.v > 0.46f && q.v < 0.64f && fabsf(q.u) < 0.42f) return fmodf((q.u + 1) * 10, 2) < 0.35f ? ink : bone;
      const float f2 = sqr(q.u) + sqr(q.v + 0.6f);
      if (f2 < 0.012f) return {255, 200, 40};
      if (f2 < 0.04f) return sinf(atan2f(q.v + 0.6f, q.u) * 5) > 0 ? C3{80, 200, 220} : C3{255, 90, 170};
      return bone;
    }
    case SPH_CHIP: {  // a poker chip, spinning, with a heart in the middle
      const float r = sqrtf(q.u * q.u + q.v * q.v), a = atan2f(q.v, q.u) + t * 0.8f;
      const C3 red = {206, 34, 52}, cream = {246, 238, 222};
      if (r > 0.8f) return cosf(8 * a) > 0.45f ? cream : red;
      if (r > 0.66f) return red;
      if (r > 0.6f) return cosf(24 * a) > 0 ? cream : red;
      if (r > 0.56f) return red;
      const float x = q.u / 0.36f, y = -(q.v - 0.04f) / 0.36f, h = x * x + y * y - 1;
      return h * h * h - x * x * y * y * y < 0 ? red : cream;
    }
    case SPH_ROULETTE: {  // the wheel turns one way, the ball rolls the other
      const float r = sqrtf(q.u * q.u + q.v * q.v), a = atan2f(q.v, q.u);
      const float bx = q.u - 0.76f * cosf(-t * 2.1f), by = q.v - 0.76f * sinf(-t * 2.1f);
      if (bx * bx + by * by < 0.006f) return {252, 252, 248};
      if (r > 0.92f) return {116, 66, 38};
      if (r > 0.62f) {
        const float w = fmodf((a + t * 0.9f) / (2 * PI) * 37 + 370, 37);
        if (w - floorf(w) < 0.12f) return {220, 180, 90};
        const int k = (int)w;
        return k == 0 ? C3{20, 140, 70} : k % 2 ? C3{200, 30, 40} : C3{24, 22, 28};
      }
      if (r < 0.16f) return {232, 192, 96};
      return cosf(4 * (a + t * 0.9f)) > 0.96f ? C3{232, 192, 96} : C3{150, 92, 52};
    }
    case SPH_DONUT: {  // pink frosting and sprinkles, turning slowly
      const float r = sqrtf(q.u * q.u + q.v * q.v), a = atan2f(q.v, q.u) + t * 0.3f;
      if (r < 0.28f) return {20, 18, 30};
      if (r > 0.38f && r < 0.84f + 0.05f * sinf(7 * a)) {
        const int cell = (int)((a + PI * 4) * 9) * 7 + (int)(r * 14);
        const uint32_t h = hash2(cell, 17);
        if (h % 5 == 0 && fmodf((a + PI * 4) * 9, 1) < 0.45f) {
          static const C3 SPR[4] = {{255, 240, 120}, {120, 200, 255}, {255, 255, 255}, {140, 230, 140}};
          return SPR[(h >> 4) % 4];
        }
        return {255, 150, 196};
      }
      return mix({224, 168, 100}, {176, 112, 60}, fabsf(r - 0.62f) * 2.5f);
    }
    case SPH_BEACH: {  // a beach ball, rolling
      if (fabsf(q.lat) > 1.2f) return {250, 250, 250};
      static const C3 B[6] = {{230, 50, 60}, {250, 250, 250}, {50, 120, 220}, {250, 250, 250}, {255, 206, 40}, {250, 250, 250}};
      const float lon = fmodf(q.lon + t * 0.8f + 20 * PI, 2 * PI);
      return B[(int)(lon / (2 * PI) * 6) % 6];
    }
    case SPH_FISH: {  // a goldfish bowl
      if (q.v < -0.55f) return mix({190, 225, 240}, {150, 200, 230}, (q.v + 1) * 2);
      if (q.v > 0.74f) return hash2((int)((q.u + 1) * 14), (int)(q.v * 14)) % 3 ? C3{220, 190, 140} : C3{170, 130, 90};
      for (int k = 0; k < 3; k++) {  // bubbles
        const float bx = q.u - (-0.4f + k * 0.35f), by = q.v - (0.7f - fmodf(t * 0.35f + k * 0.45f, 1.3f));
        if (bx * bx + by * by < 0.003f) return {225, 245, 255};
      }
      const float dir = cosf(t * 0.6f) > 0 ? 1 : -1, fx = 0.45f * sinf(t * 0.6f), fy = 0.08f * sinf(t * 1.3f);
      const float x = (q.u - fx) * dir, y = q.v - fy;
      if (sqr(x / 0.28f) + sqr(y / 0.16f) < 1) return sqr(x - 0.14f) + sqr(y + 0.04f) < 0.0012f ? C3{20, 18, 30} : C3{255, 140, 40};
      if (x < -0.22f && x > -0.42f && fabsf(y) < (-0.22f - x) * 1.1f) return {255, 110, 30};
      return mix({110, 190, 240}, {40, 110, 200}, (q.v + 0.55f) / 1.3f);
    }
    case SPH_GLOBE: {  // a snow globe: a little tree in the snow, flakes drifting down
      if (q.v > 0.72f) return {136, 86, 50};
      for (int k = 0; k < 14; k++) {
        const float fx = -0.8f + (hash2(k, 3) % 160) / 100.0f + 0.05f * sinf(t + k), fy = fmodf(t * 0.16f + k * 0.12f, 1.7f) - 0.95f;
        if (sqr(q.u - fx) + sqr(q.v - fy) < 0.0025f) return {255, 255, 255};
      }
      if (q.v > 0.38f + 0.05f * sinf(q.u * 5)) return {240, 246, 255};
      if (fabsf(q.u) < 0.05f && q.v > 0.25f) return {110, 70, 40};
      if (q.v > -0.45f && q.v < 0.28f && fabsf(q.u) < (q.v + 0.45f) * 0.5f) return fmodf(q.v * 8, 1) < 0.15f ? C3{30, 110, 50} : C3{40, 150, 70};
      if (sqr(q.u) + sqr(q.v + 0.5f) < 0.004f) return {255, 220, 80};
      return mix({50, 70, 140}, {110, 140, 200}, (q.v + 1) / 1.4f);
    }
    case SPH_FLAG_US: case SPH_FLAG_MX: case SPH_FLAG_IN: {  // waving
      const float w = q.v + 0.07f * sinf(q.u * 4 - t * 3), shade = 0.9f + 0.1f * cosf(q.u * 4 - t * 3);
      C3 c;
      if (img == SPH_FLAG_US) {
        if (q.u < -0.05f && w < 0.05f) {
          c = fmodf((q.u + 2) * 6, 1) < 0.35f && fmodf((w + 2) * 6, 1) < 0.35f ? C3{250, 250, 250} : C3{40, 60, 140};
        } else {
          c = (int)((w + 1.2f) / 2.4f * 13) % 2 ? C3{250, 250, 250} : C3{200, 30, 50};
        }
      } else if (img == SPH_FLAG_MX) {
        const float r2 = q.u * q.u + sqr(w);
        if (r2 < 0.03f) c = {160, 110, 50};
        else if (r2 < 0.05f && w > 0) c = {40, 130, 60};
        else c = q.u < -0.33f ? C3{0, 120, 70} : q.u > 0.33f ? C3{206, 17, 38} : C3{248, 248, 244};
      } else {
        const float r = sqrtf(q.u * q.u + w * w), a = atan2f(w, q.u);
        (void)a;
        if (r < 0.32f && (r > 0.22f || r < 0.08f)) c = {20, 30, 130};  // the wheel, as big as it can be read
        else c = w < -0.33f ? C3{255, 153, 51} : w > 0.33f ? C3{19, 136, 8} : C3{248, 248, 244};
      }
      return {c.r * shade, c.g * shade, c.b * shade};
    }
    default:
      return {20, 18, 30};
  }
}

int sphereAt(uint32_t slot) {
  if (sphereHeld >= 0) return sphereHeld;
  uint8_t special[SPH_COUNT];
  int n = 0;
  for (int i = SPH_EVERYDAY; i < SPH_COUNT; i++)
    if (info.sphere & (1u << i)) special[n++] = i;
  if (n && (slot & 1) == 0) return special[(slot / 2) % n];
  return (n ? slot / 2 : slot) % SPH_EVERYDAY;
}

void drawSphere(const Canvas &c, uint32_t now) {
  const uint32_t SLOT = 12000, WIPE = 500;
  const uint32_t slot = now / SLOT, into = now % SLOT;
  const int img = sphereAt(slot), old = sphereAt(slot - 1);
  const float t = now / 1000.0f, wipe = into < WIPE ? (float)into / WIPE : 2;
  const float dim = 1 - 0.15f * (1 - nightF);
  for (int i = 0; i < nSph; i++) {
    if (!sph[i].seen) continue;
    SphPx q;
    q.x = sph[i].x;
    q.y = sph[i].y;
    q.u = (q.x + 0.5f - SPHERE_X) / SPHERE_R;
    q.v = (q.y + BAND_LY + 0.5f - SPHERE_Y) / SPHERE_R;
    q.z = sqrtf(fmaxf(0, 1 - q.u * q.u - q.v * q.v));
    q.lon = atan2f(q.u, q.z);
    q.lat = asinf(q.v);
    C3 col = spherePixel((q.u + 1) / 2 < wipe ? img : old, q, t);
    const float k = (0.6f + 0.4f * q.z) * dim;
    col = {col.r * k, col.g * k, col.b * k};
    if (sqr(q.u + 0.42f) + sqr(q.v + 0.45f) < 0.035f) col = mix(col, {255, 255, 255}, 0.4f);
    c.block(q.x * 2, q.y * 2, 2, 2, pack(col));
  }
}

void sceneRainImpl(const Canvas &c, uint32_t now);

// The game room's TV: a little runner hops over blocks, forever. Everything follows from the
// time, so it keeps no state. Drawn at full resolution (the room is at half).
void drawScreen(const Canvas &c, uint32_t now) {
  if (!room || !room->sx1) return;
  const int X = room->sx0 * 2, Y = (room->sy0 - BAND_LY) * 2;
  const int W = (room->sx1 - room->sx0 + 1) * 2, H = (room->sy1 - room->sy0 + 1) * 2;
  static uint16_t sky, star, hill, ground, groundTop, groundDot, block, blockTop, hero, heroEye, coin;
  static bool ready = false;
  if (!ready) {
    sky = pack({28, 32, 84}), star = pack({200, 210, 255}), hill = pack({44, 60, 120});
    ground = pack({70, 170, 80}), groundTop = pack({150, 230, 120}), groundDot = pack({50, 130, 64});
    block = pack({230, 80, 110}), blockTop = pack({255, 150, 170}), hero = pack({255, 214, 70}), heroEye = pack({30, 24, 40});
    coin = pack({255, 236, 120});
    ready = true;
  }
  const Canvas s = c.clipped(X, Y, X + W, Y + H);
  const int gy = Y + H - 9;  // the ground's top
  const uint32_t scroll = now / 22;  // about 45 pixels a second
  s.block(X, Y, W, H, sky);
  for (int i = 0; i < 7; i++) {  // stars, drifting slowly
    const uint32_t h = hash2(i, 7);
    s.block(X + (int)((h % 400 + 400 - (scroll / 6) % 400) % 400) % W, Y + 2 + (h >> 9) % (H / 2), 1, 1, star);
  }
  for (int x = 0; x < W; x++) {  // hills, at half speed
    const int hx = x + (int)(scroll / 2);
    const int hh = 6 + (int)(5 * sinf(hx * 0.07f) + 3 * sinf(hx * 0.19f + 1));
    s.block(X + x, gy - hh, 1, hh, hill);
  }
  s.block(X, gy, W, H - (gy - Y), ground);
  s.block(X, gy, W, 1, groundTop);
  for (int x = -(int)(scroll % 6); x < W; x += 6) s.block(X + x, gy + 4, 2, 1, groundDot);
  // Blocks to jump: one every 40 to 70 pixels of track.
  const int heroX = 14, heroW = 6;
  int jump = 0;
  const int first = (int)(scroll / 55) - 1;
  for (int i = first; i < first + 4; i++) {
    const int bx = i * 55 + (int)(hash2(i, 3) % 16) - (int)scroll;
    const int bh = 5 + (int)(hash2(i, 5) % 6);
    s.block(X + bx, gy - bh, 5, bh, block);
    s.block(X + bx, gy - bh, 5, 1, blockTop);
    if (hash2(i, 9) % 2) s.block(X + bx + 1, gy - bh - 9 - (int)((now / 300 + i) % 2), 3, 3, coin);
    const int d = bx - heroX;  // a jump that clears it: up as it comes, down once past
    if (d > -10 && d < 17) jump = max(jump, (int)(16 - sqr((d - 3) * 0.2f) * 2.6f));
  }
  const int hy = gy - heroW - max(0, jump);
  s.block(X + heroX, hy, heroW, heroW, hero);
  s.block(X + heroX + 4, hy + 1, 1, 2, heroEye);
  if (jump <= 0 && (now / 120) % 2) s.block(X + heroX + 1, hy + heroW - 1, 2, 1, heroEye);  // running feet
}

// Indoors, sky effects show only through the window: the room is drawn back over them.
void coverWithRoom(const Canvas &c) {
  if (!room) return;
  for (int r = 0; r < BAND_LH; r++) {
    const int ly = BAND_LY + r;
    const uint16_t *src = bandBg + r * LW;
    uint16_t *dst = c.p + (2 * r) * c.w;
    bool any = false;
    for (int lx = 0; lx < LW; lx++)
      if (roomClass(lx, ly) != R_T) {
        dst[2 * lx] = dst[2 * lx + 1] = src[lx];
        any = true;
      }
    if (any) memcpy(dst + c.w, dst, c.w * sizeof(uint16_t));
  }
}

// The "Welcome to Fabulous Las Vegas" sign, at the south end of the Strip (the left), in front of the Luxor.
constexpr int SIGN_X = 30, SIGN_Y = 50, SIGN_W = 60, SIGN_H = 24;  // clear of Excalibur, below the Luxor's tip
void drawSign(TFT_eSprite &band, uint32_t now) {
  const bool lit = nightF > 0.35f;
  const int cx = SIGN_X + SIGN_W / 2, mid = SIGN_Y + SIGN_H / 2;
  const uint16_t post = lit ? rgb(70, 70, 90) : rgb(150, 150, 160), ink = rgb(40, 26, 52);
  band.fillRect(cx - 12, SIGN_Y + SIGN_H - 2, 3, GROUND_Y - BAND_Y - SIGN_Y - SIGN_H + 4, post);
  band.fillRect(cx + 9, SIGN_Y + SIGN_H - 2, 3, GROUND_Y - BAND_Y - SIGN_Y - SIGN_H + 4, post);
  // a long diamond: points left and right, flat top and bottom
  const int l = SIGN_X, r = SIGN_X + SIGN_W - 1, t = SIGN_Y, b = SIGN_Y + SIGN_H - 1, k = 8;
  const uint16_t face = lit ? rgb(255, 250, 236) : rgb(244, 238, 222);
  band.fillRect(l + k, t, SIGN_W - 2 * k, SIGN_H, face);
  band.fillTriangle(l, mid, l + k, t, l + k, b, face);
  band.fillTriangle(r, mid, r - k, t, r - k, b, face);
  band.drawLine(l + k, t, r - k, t, ink);
  band.drawLine(l + k, b, r - k, b, ink);
  band.drawLine(l, mid, l + k, t, ink);
  band.drawLine(l, mid, l + k, b, ink);
  band.drawLine(r, mid, r - k, t, ink);
  band.drawLine(r, mid, r - k, b, ink);
  // the starburst on top
  const uint16_t star = lit ? rgb(255, 214, 70) : rgb(226, 176, 60);
  for (int a = 0; a < 8; a++) {
    const float ang = a * PI / 4 + now / 1500.0f * (lit ? 1 : 0);
    band.drawLine(cx, t - 5, cx + (int)roundf(cosf(ang) * 4), t - 5 + (int)roundf(sinf(ang) * 4), star);
  }
  band.fillRect(cx - 1, t - 6, 3, 3, rgb(255, 250, 220));
  // WELCOME in white on red dots, then LAS VEGAS in red
  static const char W[] = "WELCOME";
  for (int i = 0; i < 7; i++) {
    const int x = cx - 24 + i * 7;
    band.fillCircle(x + 3, t + 6, 3, rgb(220, 40, 50));
    band.drawChar(x + 1, t + 3, W[i], rgb(255, 255, 255), rgb(220, 40, 50), 1);
  }
  band.setTextSize(1);
  band.setTextColor(rgb(214, 30, 44));
  band.setCursor(cx - 26, t + 13);
  band.print("LAS VEGAS");
  // bulbs chase around the edge
  const int n = 20;
  for (int i = 0; i < n; i++) {
    const float u = (float)i / n;
    int x, y;
    if (u < 0.5f) {  // top edge, left to right, then the right point
      const float v = u * 2;
      x = l + (int)(v * (SIGN_W - 1)), y = v < 0.17f ? mid - (int)(v / 0.17f * (mid - t)) : v > 0.83f ? t + (int)((v - 0.83f) / 0.17f * (mid - t)) : t;
    } else {
      const float v = (u - 0.5f) * 2;
      x = r - (int)(v * (SIGN_W - 1)), y = v < 0.17f ? mid + (int)(v / 0.17f * (b - mid)) : v > 0.83f ? b - (int)((v - 0.83f) / 0.17f * (b - mid)) : b;
    }
    const bool on = lit ? (i + now / 180) % 3 != 0 : i % 2 == 0;
    band.fillRect(x - 1, y - 1, 2, 2, on ? rgb(255, 230, 120) : rgb(150, 110, 60));
  }
}

// The Bellagio fountains, in front of Paris (Bellagio sits across the street from it).
constexpr int FTN_X0 = 92, FTN_X1 = 172, FTN_BASE = GROUND_Y - BAND_Y - 2;
uint32_t ftnFrom = 0, ftnUntil = 0;
int ftnShow = 0;
void drawFountains(const Canvas &c, uint32_t now) {
  if ((int32_t)(now - ftnUntil) >= 0 || (int32_t)(now - ftnFrom) < 0) return;
  const float t = (now - ftnFrom) / 1000.0f, len = (ftnUntil - ftnFrom) / 1000.0f;
  const float env = min(1.0f, min(t / 2.5f, (len - t) / 2.5f));
  const uint16_t water = pack(mix({236, 246, 255}, {255, 240, 210}, nightF * 0.6f));
  const uint16_t mist = pack(mix(bandC[NBANDS - 1], {230, 240, 255}, 0.55f));
  constexpr int JETS = 14;
  for (int j = 0; j < JETS; j++) {
    const float u = (float)j / (JETS - 1);
    float h;
    switch (ftnShow) {
      case 0: h = 0.55f + 0.45f * sinf(t * 2.2f - u * 6); break;               // a wave rolls along
      case 1: h = (j & 1) ? 0.5f + 0.5f * sinf(t * 3) : 0.5f - 0.5f * sinf(t * 3); break;  // take turns
      default: h = 0.35f + 0.65f * fabsf(sinf(t * 1.4f + fabsf(u - 0.5f) * 4)); break;   // from the middle out
    }
    const int top = FTN_BASE - (int)(env * h * 46) - 4;
    const int x = FTN_X0 + (int)(u * (FTN_X1 - FTN_X0));
    for (int y = top; y < FTN_BASE; y += 2) c.block(x, y, 2, 2, ((y + (int)(now / 60)) & 6) ? water : mist);
    c.block(x - 2, top - 2, 6, 3, mist);  // spray at the top
    c.block(x - 1, top - 3, 4, 2, water);
  }
  for (int i = 0; i < 18; i++) {  // mist drifting over them
    const float mx = FTN_X0 + fmodf(i * 37 + t * 8, FTN_X1 - FTN_X0);
    const float my = FTN_BASE - 6 - (hashXY(i, 7) % 20) - 4 * sinf(t + i);
    c.block((int)mx, (int)my, 2, 2, mist);
  }
}

// Planes coming in to land, low over the Strip.
struct Plane {
  float x, y;
  bool on;
};
Plane plane = {0, 0, false};
uint32_t nextPlane = 0;
void drawPlane(const Canvas &c, uint32_t now, float dt) {
  if (!plane.on) {
    if ((int32_t)(now - nextPlane) < 0) return;
    plane = {(float)SCREEN_W + 8, (float)random(4, 14), true};
    nextPlane = now + random(45000, 120000);
  }
  plane.x -= 26 * dt;
  plane.y += 2.2f * dt;
  if (plane.x < -12) {
    plane.on = false;
    return;
  }
  const int x = (int)plane.x, y = (int)plane.y;
  if (nightF > 0.4f) {  // just its lights
    c.block(x, y, 2, 2, pack({255, 250, 230}));
    if ((now / 500) & 1) c.block(x + 6, y - 1, 2, 2, pack({255, 60, 60}));
    if ((now / 700) & 1) c.block(x + 3, y + 1, 1, 1, pack({90, 255, 120}));
  } else {
    const uint16_t body = pack(mix(bandC[3], {90, 92, 110}, 0.7f));
    c.block(x, y, 9, 2, body);
    c.block(x + 7, y - 2, 2, 2, body);  // tail
    c.block(x + 3, y + 1, 3, 1, body);  // wing
  }
}

// ---- Sky visitors: a plane towing a banner, a blimp, hot-air balloons (by day); shooting stars
// (clear nights); a drone show on a few nights a year. The blimp, the balloons and the stars pass
// behind the buildings; the banner flies in front so it can be read.
const char *banners[4] = {};
int nBanners = 0, bannerAt = 0;
bool bannerDay = false;  // a birthday or an anniversary: the plane comes by more often
enum Visitor : uint8_t { V_NONE, V_BANNER, V_BLIMP, V_BALLOONS };
Visitor visitor = V_NONE;
uint32_t visitorFrom = 0, nextVisitor = 120000, nextShoot = 30000, shootFrom = 0;
float shootX = 0, shootY = 0, shootDir = 1;
bool shooting = false;
int dronesTest = -1;  // serial "sky 4": 1 on, -1 follow the theme

bool skyAt(int x, int y) {  // open sky at this band pixel: not a building, not the ground
  if (x < 0 || x >= SCREEN_W || y < 0) return false;
  const int lx = x >> 1, ly = BAND_LY + (y >> 1);
  if (ly < SKY_Y0) return true;
  if (ly >= SKY_Y0 + SKY_ROWS) return false;
  if (!skyData) return true;
  const uint8_t b = skyData[(ly - SKY_Y0) * (SKY_W / 2) + (lx >> 1)];
  return ((lx & 1) ? (b & 15) : (b >> 4)) == S_T;
}

void skyBlock(const Canvas &c, int x, int y, int w, int h, uint16_t col) {
  for (int yy = y; yy < y + h; yy++)
    for (int xx = x; xx < x + w; xx++)
      if (skyAt(xx, yy)) c.block(xx, yy, 1, 1, col);
}

void drawBanner(TFT_eSprite &band, const Canvas &c, int x, int y, const char *raw) {
  char text[48];  // a \x03 in the message becomes a little drawn heart at the end
  int n = 0;
  bool heart = false;
  for (const char *q = raw; *q && n < (int)sizeof text - 1; q++)
    if (*q == 3) heart = true;
    else text[n++] = *q;
  while (n && text[n - 1] == ' ') n--;
  text[n] = 0;
  const int bw = n * 6 + 8 + (heart ? 9 : 0), bh = 11;
  const uint16_t body = pack(mix(bandC[3], {90, 92, 110}, 0.7f)), rope = pack(mix(bandC[3], {60, 60, 70}, 0.6f));
  c.block(x - 10, y, 10, 2, body);  // the plane, flying right
  c.block(x - 10, y - 2, 2, 2, body);
  c.block(x - 6, y + 2, 3, 1, body);
  c.block(x - 1, y - 1, 1, 1, body);
  for (int k = 0; k < 9; k++) c.block(x - 11 - k, y + 1 + k / 5, 1, 1, rope);
  const int bx = x - 20 - bw, by = y - 3;
  c.block(bx, by, bw, bh, pack({250, 248, 240}));
  c.block(bx, by, bw, 1, pack({200, 196, 190}));
  c.block(bx, by + bh - 1, bw, 1, pack({200, 196, 190}));
  c.block(bx, by, 2, bh, pack({200, 196, 190}));
  band.setTextFont(1);
  band.setTextSize(1);
  band.setTextDatum(TL_DATUM);
  band.setTextColor(rgb(214, 40, 70));
  band.drawString(text, bx + 5, by + 2);
  if (heart) {
    const uint16_t red = pack({214, 40, 70});
    const int hx = bx + 7 + n * 6, hy = by + 3;
    c.block(hx, hy, 2, 1, red), c.block(hx + 3, hy, 2, 1, red);
    c.block(hx - 1, hy + 1, 7, 2, red);
    c.block(hx, hy + 3, 5, 1, red), c.block(hx + 1, hy + 4, 3, 1, red), c.block(hx + 2, hy + 5, 1, 1, red);
  }
}

void drawBlimp(const Canvas &c, int x0, int y, uint32_t now) {  // nose on the left
  const bool dark = nightF > 0.5f;
  const uint16_t body = pack(dark ? C3{60, 62, 84} : mix(bandC[3], {216, 220, 230}, 0.8f));
  const uint16_t shade = pack(dark ? C3{44, 46, 64} : mix(bandC[3], {160, 166, 186}, 0.8f));
  const uint16_t stripe = pack(dark ? C3{96, 44, 66} : C3{222, 74, 96});
  for (int dy = -6; dy <= 6; dy++) {
    const int w = (int)(20 * sqrtf(max(0.0f, 1 - sqr(dy / 6.6f))));
    skyBlock(c, x0 + 20 - w, y + dy, 2 * w + 1, 1, dy >= 3 ? shade : (dy == 0 || dy == 1) ? stripe : body);
  }
  skyBlock(c, x0 + 35, y - 8, 4, 4, shade);  // the tail fins
  skyBlock(c, x0 + 35, y + 5, 4, 3, shade);
  skyBlock(c, x0 + 15, y + 7, 9, 2, shade);  // the gondola
  if (dark) {  // its sign: dots chasing along the side, and a red light on the tail
    for (int k = 0; k < 9; k++)
      if ((k + now / 200) % 3 == 0) skyBlock(c, x0 + 7 + k * 3, y - 3, 2, 1, pack({255, 220, 120}));
    if ((now / 600) & 1) skyBlock(c, x0 + 38, y - 8, 1, 1, pack({255, 60, 60}));
  }
}

void drawBalloon(const Canvas &c, int cx, int cy, C3 a, C3 b) {
  const float lit = 0.9f - nightF * 0.4f;
  const uint16_t ca = pack(mix(bandC[3], a, lit)), cb = pack(mix(bandC[3], b, lit));
  const uint16_t rope = pack(mix(bandC[3], {70, 60, 60}, 0.7f)), basket = pack(mix(bandC[3], {140, 96, 60}, 0.85f));
  for (int dy = -7; dy <= 8; dy++) {
    const float w = dy <= 2 ? 7.2f * sqrtf(max(0.0f, 1 - sqr(dy / 7.6f))) : 6.7f * (1 - (dy - 2) / 7.5f);
    const int iw = (int)(w + 0.5f);
    for (int dx = -iw; dx <= iw; dx++) skyBlock(c, cx + dx, cy + dy, 1, 1, ((dx + 9) * 3 / (2 * iw + 2)) % 2 ? ca : cb);
  }
  skyBlock(c, cx - 2, cy + 9, 1, 2, rope);
  skyBlock(c, cx + 2, cy + 9, 1, 2, rope);
  skyBlock(c, cx - 2, cy + 11, 5, 3, basket);
}

// The drone show: 64 lights moving between pictures, each in -1..1 (y down).
constexpr int ND = 64;
enum DroneShape : uint8_t { SH_HEART, SH_STAR, SH_SMILE, SH_NUMBER, SH_CAKE, SH_RINGS };

void dronePoint(int shape, int num, int i, float &x, float &y) {
  switch (shape) {
    case SH_HEART: {
      const float t = i * 2 * PI / ND, s = sinf(t);
      x = 16 * s * s * s / 17;
      y = -(13 * cosf(t) - 5 * cosf(2 * t) - 2 * cosf(3 * t) - cosf(4 * t)) / 17 - 0.1f;
      return;
    }
    case SH_STAR: {
      const float u = i * 10.0f / ND;
      const int k = (int)u;
      const float f = u - k;
      auto vx = [](int k, float &px, float &py) {
        const float r = (k & 1) ? 0.42f : 1.0f, a = -PI / 2 + k * PI / 5;
        px = r * cosf(a), py = r * sinf(a) + 0.1f;
      };
      float x0, y0, x1, y1;
      vx(k, x0, y0);
      vx(k + 1, x1, y1);
      x = x0 + (x1 - x0) * f, y = y0 + (y1 - y0) * f;
      return;
    }
    case SH_SMILE:
      if (i < 40) {
        x = cosf(i * 2 * PI / 40), y = sinf(i * 2 * PI / 40);
      } else if (i < 48) {
        x = (i < 44 ? -0.36f : 0.36f), y = -0.42f + (i % 4) * 0.1f;
      } else {
        const float a = 0.18f * PI + (i - 48) * 0.64f * PI / 15;
        x = 0.58f * cosf(a), y = 0.58f * sinf(a) - 0.02f;
      }
      return;
    case SH_NUMBER: {  // the digits of num in a 3x5 font, one light per lit cell (repeats fill the rest)
      static const uint16_t FONT[10] = {0x7B6F, 0x2C97, 0x73E7, 0x73CF, 0x5BC9, 0x79CF, 0x79EF, 0x7249, 0x7BEF, 0x7BCF};
      char d[6];
      const int nd = snprintf(d, sizeof d, "%d", constrain(num, 0, 99999));
      int total = 0;
      for (int k = 0; k < nd; k++) total += __builtin_popcount(FONT[d[k] - '0']);
      int want = total ? i % total : 0;
      const int W = nd * 4 - 1;
      const float cell = 2.0f / max(W, 7);
      x = y = 0;
      for (int k = 0; k < nd; k++)
        for (int b = 0; b < 15; b++)
          if ((FONT[d[k] - '0'] & (0x4000 >> b)) && want-- == 0) {
            x = -W * cell / 2 + (k * 4 + b % 3 + 0.5f) * cell;
            y = (b / 3 - 2) * cell;
            return;
          }
      return;
    }
    case SH_CAKE:
      if (i < 20) {
        x = -0.8f + i * 1.6f / 19, y = 0.85f;
      } else if (i < 36) {
        x = -0.8f + (i - 20) * 1.6f / 15, y = 0.2f + 0.06f * sinf((i - 20) * 1.3f);
      } else if (i < 44) {
        x = (i < 40 ? -0.8f : 0.8f), y = 0.3f + ((i - 36) % 4) * 0.15f;
      } else if (i < 56) {
        const int k = (i - 44) / 4;
        x = -0.45f + k * 0.45f, y = 0.1f - ((i - 44) % 4) * 0.13f;
      } else {
        const int k = (i - 56) % 3;
        x = -0.45f + k * 0.45f, y = -0.5f - (i >= 59) * 0.08f;
      }
      return;
    default: {  // SH_RINGS
      const float t = i * 2 * PI / (ND / 2);
      x = (i < ND / 2 ? -0.34f : 0.34f) + 0.55f * cosf(t), y = 0.1f + 0.55f * sinf(t);
      return;
    }
  }
}

void drawDrones(const Canvas &c, uint32_t now) {
  uint8_t show = info.drones ? info.drones : DS_LOVE;
  int8_t seq[4];
  int n = 4;
  switch (show) {
    case DS_NEWYEAR: seq[0] = info.droneNum ? SH_NUMBER : SH_STAR, seq[1] = SH_STAR, seq[2] = SH_HEART, seq[3] = SH_SMILE; break;
    case DS_BIRTHDAY: seq[0] = SH_CAKE, seq[1] = SH_HEART, seq[2] = SH_STAR, seq[3] = SH_SMILE; break;
    case DS_STARS: seq[0] = SH_STAR, seq[1] = SH_HEART, seq[2] = SH_SMILE, n = 3; break;
    default: seq[0] = SH_HEART, seq[1] = SH_RINGS, seq[2] = info.droneNum ? SH_NUMBER : SH_HEART, seq[3] = SH_SMILE; break;
  }
  static const C3 COL[] = {{255, 80, 130}, {255, 214, 90}, {255, 232, 110}, {170, 228, 255}, {255, 160, 210}, {255, 220, 140}};
  const uint32_t HOLD = 7000, MOVE = 2000;
  const int idx = (now / HOLD) % n, prev = (idx + n - 1) % n;
  float t = min(1.0f, (now % HOLD) / (float)MOVE);
  t = t * t * (3 - 2 * t);
  const int a = seq[prev], b = seq[idx];
  const float sa = a == SH_NUMBER ? 36 : 23, sb = b == SH_NUMBER ? 36 : 23;
  // Each picture goes up on the side of the sky away from the pet (the drones fly over between).
  static int lastIdx = -1;
  static float cxFrom = 84, cxTo = 84;
  if (idx != lastIdx) {
    lastIdx = idx;
    cxFrom = cxTo;
    cxTo = petX() + 32 < SCREEN_W / 2 ? SCREEN_W - 80 : 80;
  }
  const float cx = cxFrom + (cxTo - cxFrom) * t;
  const C3 col = mix(COL[a], COL[b], t);
  const uint16_t on = pack(col), dim = pack(mix(col, {40, 40, 80}, 0.55f));
  for (int i = 0; i < ND; i++) {
    float ax, ay, bx, by;
    dronePoint(a, info.droneNum, i, ax, ay);
    dronePoint(b, info.droneNum, i, bx, by);
    const float x = cx + (ax * sa) + (bx * sb - ax * sa) * t, y = 25 + (ay * sa) + (by * sb - ay * sa) * t;
    c.block((int)x, (int)y, 2, 2, hash2(i, now / 260) % 7 ? on : dim);
  }
}

bool dronesNow() {
  if (dronesTest == 1) return true;
  if (!(info.fx & FX_DRONES) || nightF < 0.4f) return false;
  if (info.drones == DS_NEWYEAR) {  // the drones spell the new year from 11:50; at midnight, fireworks
    if (info.minute >= 23 * 60 + 50) return true;
    if (info.minute < 10) return false;
  }
  return !(info.fx & FX_FIREWORKS) || (info.minute / 5) % 2 == 0;  // with fireworks, five minutes each
}

void drawSkyVisitors(TFT_eSprite &band, const Canvas &c, uint32_t now) {
  const bool wet = info.fx & (FX_RAIN | FX_SNOW | FX_STORM);
  const bool clear = info.code < 0 || info.code <= 2;  // clear to partly cloudy
  if (visitor == V_NONE && (int32_t)(now - nextVisitor) >= 0) {
    nextVisitor = now + (bannerDay ? random(6, 12) : random(15, 40)) * 60000UL;
    if (nightF < 0.3f && !wet) {
      const bool morning = info.minute >= info.sunrise && info.minute < info.sunrise + 180;
      const int r = random(100);
      visitor = morning && clear && r < 45 ? V_BALLOONS : nBanners && (r < 70 || bannerDay) ? V_BANNER : V_BLIMP;
      visitorFrom = now;
    }
  }
  const float t = (now - visitorFrom) / 1000.0f;
  switch (visitor) {
    case V_BANNER: {
      if (!nBanners) {
        visitor = V_NONE;
        break;
      }
      const char *text = banners[bannerAt % nBanners];
      const int x = (int)(t * 24);  // the plane's nose; the banner trails behind it
      if (x - 20 - (int)strlen(text) * 6 - 17 > SCREEN_W) {
        visitor = V_NONE;
        bannerAt++;
        break;
      }
      drawBanner(band, c, x, 11 + (int)(1.5f * sinf(t * 1.3f)), text);
      break;
    }
    case V_BLIMP: {
      const int x = SCREEN_W + 4 - (int)(t * 7);
      if (x < -44) {
        visitor = V_NONE;
        break;
      }
      drawBlimp(c, x, 12, now);
      break;
    }
    case V_BALLOONS: {
      static const C3 COLS[3][2] = {{{232, 70, 70}, {255, 214, 80}}, {{70, 130, 230}, {245, 245, 250}}, {{80, 190, 110}, {255, 150, 60}}};
      bool any = false;
      for (int i = 0; i < 3; i++) {
        const float y = 100 + i * 16 - t * (2.2f + i * 0.4f), x = 46 + i * 108 + t * 2.5f + 6 * sinf(t * 0.3f + i);
        if (y < -16 || x > SCREEN_W + 10) continue;
        any = true;
        drawBalloon(c, (int)x, (int)y, COLS[i][0], COLS[i][1]);
      }
      if (!any) visitor = V_NONE;
      break;
    }
    default:
      break;
  }

  if (!shooting && nightF > 0.7f && clear && !wet && (int32_t)(now - nextShoot) >= 0) {
    shooting = true;
    shootFrom = now;
    shootX = random(40, 280), shootY = random(2, 14), shootDir = random(2) ? 1 : -1;
    nextShoot = now + random(60000, 240000);
  }
  if (shooting) {
    const float st = (now - shootFrom) / 1000.0f;
    if (st > 0.7f) {
      shooting = false;
    } else {
      const float hx = shootX + shootDir * st * 150, hy = shootY + st * 55;
      for (int k = 0; k < 10; k++)
        skyBlock(c, (int)(hx - shootDir * k * 2.7f), (int)(hy - k), k ? 1 : 2, 1, pack(mix({255, 255, 240}, {40, 40, 90}, k / 10.0f)));
    }
  }
  if (dronesNow()) drawDrones(c, now);
}

// Kites on Makar Sankranti and Independence Day.
void drawKites(TFT_eSprite &band, uint32_t now) {
  static const uint16_t K[] = {rgb(255, 80, 120), rgb(255, 200, 40), rgb(60, 200, 110), rgb(80, 150, 255), rgb(255, 130, 40)};
  for (int i = 0; i < 5; i++) {
    const float t = now / 1000.0f + i * 1.9f;
    const int x = 30 + i * 62 + (int)(10 * sinf(t * 0.5f)), y = 10 + (i % 3) * 8 + (int)(4 * sinf(t * 1.1f));
    band.drawLine(x, y + 6, x - 20 + i * 8, BAND_H, rgb(235, 235, 240));
    band.fillTriangle(x, y - 6, x - 5, y, x + 5, y, K[i]);
    band.fillTriangle(x, y + 6, x - 5, y, x + 5, y, K[(i + 2) % 5]);
    band.drawLine(x - 1, y + 6, x - 3 + (int)(2 * sinf(t * 4)), y + 11, K[(i + 1) % 5]);
  }
}

// Holi: puffs of color thrown into the air.
struct Puff {
  float x, y, r;
  uint32_t born;
  uint16_t c;
};
Puff puffs[6];
uint32_t nextPuff = 0;
void drawPuffs(const Canvas &c, uint32_t now) {
  static const C3 P[] = {{255, 60, 150}, {255, 210, 40}, {60, 210, 90}, {60, 140, 255}, {170, 80, 240}, {255, 120, 40}};
  if ((int32_t)(now - nextPuff) >= 0) {
    Puff &p = puffs[random(6)];
    p = {(float)random(20, 300), (float)random(26, 66), (float)random(14, 24), now, pack(P[random(6)])};
    nextPuff = now + random(700, 1500);
  }
  for (auto &p : puffs) {
    const uint32_t age = now - p.born;
    if (!p.born || age > 2600) continue;
    const float k = age / 2600.0f, r = p.r * (0.4f + k);
    for (int i = 0; i < 48; i++) {
      if (hashXY(i, p.born) % 100 < k * 85) continue;  // thins out as it drifts away
      const float a = i * 2.4f, d = r * sqrtf((hashXY(i, 3) % 100) / 100.0f);
      c.block((int)(p.x + cosf(a) * d), (int)(p.y - age / 200.0f + sinf(a) * d * 0.7f), 3, 3, p.c);
    }
  }
}

// Cherry petals drifting down (Kyoto), and the gold twinkling on the hour after dark (Paris).
struct Petal {
  float x, y, vx, vy, ph;
};
Petal petals[16];
bool petalsReady = false;

void drawCityFx(const Canvas &c, uint32_t now, float dt) {
  if (cityFlags & assets::CF_PETALS) {
    static const uint16_t PINK[2] = {pack({255, 190, 214}), pack({255, 226, 236})};
    if (!petalsReady) {
      for (auto &p : petals) p = {(float)random(SCREEN_W), (float)random(BAND_H), -(float)random(6, 16), (float)random(8, 16), (float)random(628) / 100};
      petalsReady = true;
    }
    for (int i = 0; i < 16; i++) {
      Petal &p = petals[i];
      p.ph += dt * 2.2f;
      p.x += (p.vx + sinf(p.ph) * 10) * dt;
      p.y += p.vy * dt;
      if (p.y > BAND_H || p.x < -4) p = {(float)random(20, SCREEN_W + 40), -4, -(float)random(6, 16), (float)random(8, 16), (float)random(628) / 100};
      c.block((int)p.x, (int)p.y, 2, 1 + (sinf(p.ph) > 0), PINK[i & 1]);
    }
  }
  if ((cityFlags & assets::CF_SPARKLE) && nightF > 0.5f && info.minute % 60 < 5) {
    const uint16_t white = pack({255, 255, 240});
    for (int k = 0; k < nGold; k++)
      if (hash2(gold[k].x * 31 + gold[k].y, now / 90) % 4 == 0) c.block(gold[k].x * 2, gold[k].y * 2, 2, 2, white);
  }
}

}  // namespace

void sceneSetCity(int idx) {
  if (idx >= assets::cities()) idx = -1;
  cityIdx = idx;
  vegas = idx < 0;
  if (vegas) {
    skyData = assets::vegasSky();
    beamX = BEAM_X;
    beamY = BEAM_Y;
    cityFlags = 0;
  } else {
    const assets::City &cy = assets::city(idx);
    skyData = assets::citySky(idx);
    beamX = cy.beamX;
    beamY = cy.beamY;
    cityFlags = cy.flags;
  }
  petalsReady = false;
  findLandmarks();
  sceneSet(info);
}

int sceneCity() { return cityIdx; }

void sceneSetBanners(const char *const *lines, int n, bool special) {
  nBanners = constrain(n, 0, 4);
  for (int i = 0; i < nBanners; i++) banners[i] = lines[i];
  if (special && !bannerDay) bannerAt = 0;  // the day's own message first
  bannerDay = special;
}

void sceneSkyTest(int what) {
  if (what >= 0 && what <= 2) {
    visitor = (Visitor)(what + 1);
    visitorFrom = millis();
  } else if (what == 3) {
    shooting = true;
    shootFrom = millis();
    shootX = random(60, 260), shootY = 4, shootDir = random(2) ? 1 : -1;
  } else if (what == 4) {
    dronesTest = dronesTest == 1 ? -1 : 1;
  }
  Serial.printf("sky: visitor %d, banners %d, fx %04x, drones %d (%d), night %.2f, room %d\n", visitor, nBanners, info.fx, info.drones,
                info.droneNum, nightF, (int)info.room);
}

void sceneShowSphere(int img) { sphereHeld = img >= 0 && img < SPH_COUNT ? img : -1; }

void sceneBegin() {
  bandBg = (uint16_t *)malloc(LW * BAND_LH * sizeof(uint16_t));
  skyData = assets::vegasSky();  // Las Vegas until applyCity() says otherwise
  findLandmarks();
  sceneSet(info);
}

bool sceneDay() { return info.minute >= info.sunrise && info.minute < info.sunset; }

// The holidays' colors, in Rim order (theme.h): the wheel's rim, and the light on the back.
static const C3 RIMS[][3] = {
    {}, {{255, 214, 90}, {255, 250, 240}, {255, 120, 190}}, {{235, 40, 50}, {60, 210, 90}, {255, 250, 235}},
    {{255, 140, 30}, {170, 80, 255}, {255, 140, 30}}, {{255, 80, 150}, {235, 30, 60}, {255, 220, 235}},
    {{40, 200, 80}, {255, 250, 240}, {255, 200, 60}}, {{255, 170, 200}, {170, 214, 250}, {255, 230, 130}},
    {{235, 30, 40}, {255, 200, 60}, {235, 30, 40}}, {{230, 40, 50}, {255, 255, 255}, {60, 90, 230}},
    {{255, 200, 60}, {255, 120, 30}, {255, 90, 170}}, {{255, 153, 51}, {255, 255, 255}, {40, 170, 40}},
    {{0, 150, 80}, {255, 255, 255}, {220, 30, 50}}, {{255, 140, 30}, {170, 80, 255}, {255, 90, 170}},
    {{150, 60, 200}, {60, 190, 80}, {255, 200, 50}}};

bool sceneRimColor(Rim r, int k, uint8_t rgb[3]) {
  if (r == RIM_RAINBOW || r >= sizeof RIMS / sizeof RIMS[0]) return false;
  const C3 &c = RIMS[r][k % 3];
  rgb[0] = c.r;
  rgb[1] = c.g;
  rgb[2] = c.b;
  return true;
}

void sceneSet(const SkyInfo &s) {
  info = s;
  wx = wxKind(s.code);
  const int sr = s.sunrise, ss = s.sunset, m = s.minute;

  // Sky colors for the time of day.
  struct KT {
    int at;
    const Key *k;
  } keys[] = {{sr - 50, &NIGHT}, {sr - 15, &DAWN1}, {sr + 15, &DAWN2}, {sr + 75, &DAY},   {ss - 75, &DAY},
              {ss - 20, &GOLDEN}, {ss + 5, &SUNSET}, {ss + 30, &DUSK},  {ss + 60, &NIGHT}};
  Key cur = NIGHT;
  for (int i = 0; i < 8; i++)
    if (m >= keys[i].at && m < keys[i + 1].at) {
      const float t = (float)(m - keys[i].at) / (keys[i + 1].at - keys[i].at);
      const Key &a = *keys[i].k, &b = *keys[i + 1].k;
      cur.night = a.night + (b.night - a.night) * t;
      cur.warm = a.warm + (b.warm - a.warm) * t;
      for (int j = 0; j < 4; j++) cur.s[j] = mix(a.s[j], b.s[j], t);
    }
  nightF = cur.night;
  warmF = cur.warm;
  for (int j = 0; j < 4; j++) stops[j] = cur.s[j];

  // Weather greys the sky.
  float grey = 0;
  switch (wx) {
    case WX_PARTLY: grey = 0.1f; break;
    case WX_CLOUDY: grey = 0.55f; break;
    case WX_FOG: grey = 0.45f; break;
    case WX_RAIN: grey = 0.6f; break;
    case WX_SNOW: grey = 0.45f; break;
    case WX_STORM: grey = 0.75f; break;
    default: break;
  }
  for (auto &c : stops) {
    const float lum = 0.3f * c.r + 0.59f * c.g + 0.11f * c.b;
    C3 g = {lum * 0.95f, lum * 0.95f, lum * 1.05f};
    if (wx == WX_STORM) g = {g.r * 0.7f, g.g * 0.7f, g.b * 0.7f};
    c = mix(c, g, grey);
  }
  for (int b = 0; b < NBANDS; b++) {
    bandC[b] = gradient((float)b / (NBANDS - 1));
    bandPx[b] = pack(bandC[b]);
  }
  const bool clearish = wx == WX_CLEAR || wx == WX_PARTLY || wx == WX_UNKNOWN;

  starsOn = nightF > 0.35f && (clearish || wx == WX_FOG);
  for (int k = 0; k < 4; k++) starPx[k] = pack(mix(bandC[2], {255, 248, 225}, nightF * (0.4f + 0.2f * k)));

  sunUp = clearish && m > sr - 10 && m < ss + 10;
  const float p = (float)(m - sr) / (ss - sr);
  sunX = 10 + p * 140;
  sunY = 104 - sinf(constrain(p, 0.0f, 1.0f) * PI) * 42;  // stays below the clock
  const bool low = sunY > 92;
  sunRimC = low ? C3{255, 140, 70} : C3{255, 206, 90};
  sunRim = pack(sunRimC);
  sunCore = pack(low ? C3{255, 200, 140} : C3{255, 246, 200});

  moonUp = (m >= ss || m < sr) && (clearish || wx == WX_FOG);
  const int nightLen = 1440 - ss + sr, into = m >= ss ? m - ss : m + 1440 - ss;
  const float q = (float)into / nightLen;
  moonX = 10 + q * 140;
  moonY = 100 - sinf(constrain(q, 0.0f, 1.0f) * PI) * 38;
  moonLit = pack({240, 236, 214});
  moonDark = pack(mix(bandC[3], {70, 70, 100}, 0.35f));

  // Clouds drift slowly through the day.
  switch (wx) {
    case WX_CLEAR: nClouds = 1; break;
    case WX_PARTLY: nClouds = 3; break;
    case WX_CLOUDY: nClouds = 6; break;
    case WX_RAIN: case WX_SNOW: case WX_STORM: nClouds = 8; break;
    case WX_FOG: nClouds = 0; break;
    default: nClouds = 2; break;
  }
  for (int i = 0; i < nClouds; i++) {
    const uint32_t h = hash2(i * 17 + 3, 99);
    clouds[i] = {fmodf((float)(h % 200) + m * 0.08f, 200.0f) - 20, 6.0f + (h >> 8) % 52, 0.8f + ((h >> 16) % 9) * 0.1f};
  }
  C3 cl = mix(mix({250, 250, 255}, {78, 70, 110}, nightF), {255, 205, 190}, warmF * 0.75f);
  C3 cs = mix(mix({208, 214, 232}, {56, 50, 86}, nightF), {214, 140, 150}, warmF * 0.75f);
  if (wx == WX_RAIN || wx == WX_STORM || wx == WX_SNOW) {
    const float d = wx == WX_STORM ? 0.55f : 0.8f;
    cl = mix(cl, C3{140 * d, 140 * d, 158 * d}, 0.6f);
    cs = mix(cs, C3{105 * d, 105 * d, 122 * d}, 0.6f);
  }
  cloudL = pack(cl);
  cloudS = pack(cs);

  // The skyline: hazy in the day, dark with lit windows and neon at night.
  const C3 hor = stops[3], dark = {16, 12, 34};
  const C3 bld = mix(hor, dark, 0.45f + 0.35f * nightF);
  const float neon = 0.35f + 0.6f * nightF;
  cls[S_MTN] = pack(mix(mix(hor, {120, 90, 130}, 0.4f), dark, 0.15f + 0.5f * nightF));
  cls[S_BLD] = pack(bld);
  cls[S_LIT] = pack(mix(bld, hor, 0.22f));
  cls[S_NEON_P] = pack(mix(bld, {255, 80, 170}, neon));
  cls[S_NEON_C] = pack(mix(bld, {80, 230, 255}, neon));
  cls[S_NEON_Y] = pack(mix(bld, {255, 220, 90}, neon + 0.05f));
  cls[S_RED] = pack({230, 40, 50});
  cls[S_GLASS] = pack(mix(bld, {10, 10, 22}, 0.45f));
  cls[S_WHEEL] = pack(mix(bld, {235, 240, 255}, 0.2f + 0.55f * nightF));
  cls[S_TUR_R] = pack(mix(bld, {225, 60, 60}, 0.6f));
  cls[S_TUR_B] = pack(mix(bld, {70, 110, 225}, 0.6f));
  cls[S_GOLD] = pack(mix(mix(hor, {205, 150, 70}, 0.6f), dark, 0.15f + 0.45f * nightF));
  cls[S_RIM] = pack(mix(bld, {235, 240, 255}, 0.7f));  // white steel by day; sceneBandBack lights it at night
  cls[S_SPHERE] = pack({22, 20, 34});
  if (!vegas) {  // the city's own colors for its landmarks
    const assets::City &cy = assets::city(cityIdx);
    for (int k = 0; k < cy.colors && k < 16; k++) {
      const assets::CityColor &o = cy.color[k];
      if (o.cls >= S_COUNT) continue;
      const C3 rgbC = {(float)o.r, (float)o.g, (float)o.b};
      cls[o.cls] = pack(mix(mix(hor, rgbC, o.day / 255.0f), mix(dark, rgbC, o.night / 255.0f), nightF));
    }
  }
  rimLit = nightF > 0.3f;
  nRimPal = s.rim == RIM_RAINBOW || s.rim >= sizeof RIMS / sizeof RIMS[0] ? 0 : 3;
  for (int k = 0; k < nRimPal; k++) rimPal[k] = pack(RIMS[s.rim][k]);
  windowsOn = nightF > 0.3f;
  winLit = pack(windowsOn ? mix(bld, {255, 214, 120}, 0.85f) : mix(bld, {225, 235, 250}, 0.25f));
  winDark = pack(mix(bld, dark, 0.2f));
  beamOn = nightF > 0.5f;
  beamPx = pack(mix(bandC[4], {215, 230, 255}, 0.55f));
  fogPx = pack(mix({200, 200, 212}, {70, 66, 90}, nightF));

  const C3 tint = {18, 26, 46};
  const float nt = 0.6f * nightF;
  if (s.snowGround) {
    grassTop = pack(mix({248, 250, 255}, tint, nt));
    grassPx = pack(mix({228, 236, 252}, tint, nt));
    grassDark = pack(mix({200, 214, 240}, tint, nt));
  } else {
    grassTop = pack(mix({125, 192, 120}, tint, nt));
    grassPx = pack(mix({95, 168, 107}, tint, nt));
    grassDark = pack(mix({64, 128, 80}, tint, nt));
  }

  // The season's touch on the grass (outdoors, without snow).
  static const C3 SPRING[] = {{255, 150, 190}, {255, 220, 90}, {250, 250, 250}, {190, 140, 240}};
  static const C3 SUMMER[] = {{206, 196, 110}, {176, 164, 92}};
  static const C3 FALL[] = {{232, 132, 40}, {204, 72, 40}, {156, 96, 52}, {232, 184, 60}};
  static const C3 WINTER[] = {{222, 234, 250}};
  const C3 *sp = nullptr;
  nSeasonPx = 0;
  switch (s.snowGround || s.room != ROOM_OUTSIDE ? SEASON_NONE : s.season) {
    case SEASON_SPRING: sp = SPRING, nSeasonPx = 4, seasonMod = 17; break;
    case SEASON_SUMMER: sp = SUMMER, nSeasonPx = 2, seasonMod = 23; break;
    case SEASON_FALL: sp = FALL, nSeasonPx = 4, seasonMod = 11; break;
    case SEASON_WINTER: sp = WINTER, nSeasonPx = 1, seasonMod = 13; break;
    default: break;
  }
  for (int k = 0; k < nSeasonPx; k++) seasonPx[k] = pack(mix(sp[k], tint, nt));
  rainbowOn = (s.fx & FX_RAINBOW) && nightF < 0.5f && (clearish || wx == WX_CLOUDY);

  // Indoors: the room, lit by its lamps after dark.
  roomBits = s.room != ROOM_OUTSIDE && s.room < ROOM_COUNT ? assets::roomPx(s.room - 1) : nullptr;  // rooms.h: the same order
  const uint8_t *own = roomBits ? assets::roomArt(s.room - 1) : nullptr;  // a redrawn room has its own colors
  room = !roomBits ? nullptr : own ? (const RoomArt *)own : &ROOMS[s.room - 1];
  if (!room) info.room = ROOM_OUTSIDE;  // no room art in the pack: the pal stays outside
  if (room) {
    const float nf = min(1.0f, nightF * 1.1f);
    lampF = nightF > 0.25f ? min(1.0f, (nightF - 0.25f) * 2) : 0;
    for (int k = 0; k < R_COUNT; k++) {
      const C3 d = {(float)room->day[k][0], (float)room->day[k][1], (float)room->day[k][2]};
      const C3 n = {(float)room->night[k][0], (float)room->night[k][1], (float)room->night[k][2]};
      roomC[k] = k == R_LAMP ? mix(d, n, lampF) : mix(d, n, nf);
      roomPx[k] = pack(roomC[k]);
    }
  }
  for (int i = 0; i < nRim; i++) rim[i].seen = roomClass(rim[i].x, rim[i].y + BAND_LY) == R_T;
  for (int i = 0; i < nSph; i++) sph[i].seen = roomClass(sph[i].x, sph[i].y + BAND_LY) == R_T;

  if (bandBg)
    for (int r = 0; r < BAND_LH; r++) paintRow(BAND_LY + r, bandBg + r * LW);
}

bool sceneIndoors() { return room != nullptr; }
// Its own bed, and one more to the left of it for each one it lives with.
int sceneBedX(int which) { return info.room == ROOM_BEDROOM ? PETBED_X - which * 76 : -1; }
int sceneGameX() { return info.room == ROOM_GAME ? GAME_X : -1; }

void scenePaint(const Canvas &c, int y0) {
  uint16_t row[LW];
  for (int r = 0; r < c.h / 2; r++) {
    paintRow(y0 / 2 + r, row);
    uint16_t *dst = c.p + (2 * r) * c.w;
    for (int lx = 0; lx < LW; lx++) dst[2 * lx] = dst[2 * lx + 1] = row[lx];
    memcpy(dst + c.w, dst, c.w * sizeof(uint16_t));
  }
}

void sceneFountains(uint32_t now) {
  ftnFrom = now;
  ftnUntil = now + 45000;
  ftnShow = random(3);
}
bool sceneFountainsOn(uint32_t now) { return (int32_t)(now - ftnUntil) < 0 && (int32_t)(now - ftnFrom) >= 0; }

void sceneBedFront(const Canvas &c, int x) {
  if (info.room == ROOM_BEDROOM) putProp(c, PROP_PETBED_FRONT, x, 92);
}

void sceneBandBack(TFT_eSprite &band, uint32_t now, bool bowl, bool can) {
  const Canvas c{(uint16_t *)band.getPointer(), band.width(), band.height()};
  const float dt = lastFx ? min(0.1f, (now - lastFx) / 1000.0f) : 0;
  lastFx = now;
  for (int r = 0; r < BAND_LH; r++) {  // the still background, doubled
    const uint16_t *src = bandBg + r * LW;
    uint16_t *dst = c.p + (2 * r) * c.w;
    for (int lx = 0; lx < LW; lx++) dst[2 * lx] = dst[2 * lx + 1] = src[lx];
    memcpy(dst + c.w, dst, c.w * sizeof(uint16_t));
  }

  // The High Roller's lights chase around its rim at night; the Sphere plays its pictures.
  if (rimLit)
    for (int i = 0; i < nRim; i++) {
      const RimPx &r = rim[i];
      if (!r.seen) continue;
      const uint16_t col = nRimPal ? rimPal[(r.a / 16 + now / 250) % nRimPal] : hue(r.a + now / 14);
      c.block(r.x * 2, r.y * 2, 2, 2, col);
    }
  if (vegas) drawSphere(c, now);
  drawCityFx(c, now, dt);

  // Fireworks: a rocket climbs from the ground and bursts into two rings of sparks.
  if ((info.fx & FX_FIREWORKS) && !dronesNow() && (int32_t)(now - nextBurst) >= 0) {
    static const uint16_t colors[] = {rgb(255, 80, 130), rgb(255, 214, 70), rgb(90, 220, 255), rgb(150, 255, 120), rgb(220, 130, 255)};
    for (auto &r : rockets)
      if (!r.on) {
        r = {(float)random(24, 296), (float)(GROUND_Y - BAND_Y - 4), (float)random(4, 30), swap16(colors[random(5)]), true};
        break;
      }
    const bool finale = info.drones == DS_NEWYEAR && info.minute < 3;  // the first minutes of the year
    nextBurst = now + (finale ? random(120, 320) : random(500, 1100));
  }
  const uint16_t trail = swap16(rgb(255, 226, 170));
  for (auto &r : rockets) {
    if (!r.on) continue;
    r.y -= 120 * dt;
    if (r.y > r.top) {
      c.block((int)r.x, (int)r.y, 2, 3, trail);
      c.block((int)r.x, (int)r.y + 6, 1, 2, trail);
      continue;
    }
    r.on = false;
    int made = 0;
    for (auto &s : sparks)
      if ((int32_t)(now - s.until) >= 0 && made < 28) {
        const bool outer = made < 18;
        const float a = (outer ? made * 2 * PI / 18 : made * 2 * PI / 10 + 0.3f), v = outer ? random(64, 82) : random(30, 40);
        s = {r.x, r.top, cosf(a) * v, sinf(a) * v, now + (outer ? 1500 : 1100), r.c};
        made++;
      }
  }
  for (auto &s : sparks) {
    if ((int32_t)(now - s.until) >= 0) continue;
    s.vy += 36 * dt;
    s.vx *= 1 - 1.1f * dt;
    s.x += s.vx * dt;
    s.y += s.vy * dt;
    const uint32_t left = s.until - now;
    const int sz = left > 700 ? 3 : left > 300 ? 2 : 1;
    c.block((int)s.x, (int)s.y, sz, sz, s.c);
    if (left > 300) c.block((int)(s.x - s.vx * 0.06f), (int)(s.y - s.vy * 0.06f), 1, 1, s.c);
  }

  if (info.fx & FX_KITES && nightF < 0.6f) drawKites(band, now);
  if (!room && vegas) drawFountains(c, now);
  drawPlane(c, now, dt);
  drawSkyVisitors(band, c, now);

  // Bats on October nights.
  if (info.fx & FX_BATS)
    for (int i = 0; i < 3; i++) {
      const float bx = fmodf(now / 1000.0f * (24 + i * 6) + i * 120, SCREEN_W + 40) - 20;
      const float by = 10 + i * 9 + sinf(now / 400.0f + i) * 5;
      putProp(c, ((now / 160 + i) & 1) ? PROP_BAT1 : PROP_BAT2, (int)bx, (int)by);
    }

  // Lightning.
  if (info.fx & FX_STORM) {
    if ((int32_t)(now - nextBolt) >= 0) {
      boltX = random(40, 280);
      boltUntil = now + 150;
      nextBolt = now + random(5000, 12000);
    }
    if ((int32_t)(now - boltUntil) < 0) {
      const uint16_t col = swap16(rgb(255, 250, 200));
      int bx = boltX;
      for (int y = 0; y < 48; y += 6) {
        const int nx = bx + (int)(hashXY(boltX, y) % 9) - 4;
        for (int k = 0; k < 6; k++) c.block(bx + (nx - bx) * k / 6, y + k, 2, 2, col);
        bx = nx;
      }
    }
  }

  // Indoors, rain and snow fall outside the window.
  if (room) {
    sceneRainImpl(c, now);
    coverWithRoom(c);
    drawScreen(c, now);
  } else if (vegas) {
    drawSign(band, now);
  }

  // Decorations and the food on the grass (or the floor).
  propBlink((now / 450) & 1);
  const uint16_t d = info.deco;
  if (d & DECO_PAPEL)
    for (int x = 0; x < SCREEN_W; x += 64) putProp(c, PROP_PAPEL, x, 0);
  if (d & DECO_LANTERNS)
    for (int i = 0; i < 4; i++) putProp(c, PROP_LANTERN, 34 + i * 84, (d & DECO_PAPEL) ? 14 : 0);
  if (d & DECO_PINATA) putProp(c, PROP_PINATA, 250, (d & DECO_PAPEL) ? 14 : 0);
  if (d & DECO_TREE) putProp(c, PROP_TREE, room ? 120 : 24, 88);
  if (d & DECO_GIFTS) putProp(c, PROP_GIFTS, room ? 150 : 54, 90);
  if (d & DECO_PUMPKIN) putProp(c, PROP_PUMPKIN, room ? 140 : 26, 90);
  if (d & DECO_MARIGOLDS) putProp(c, PROP_MARIGOLDS, room ? 150 : 82, 91);
  if (d & DECO_DIYAS) {
    putProp(c, PROP_DIYAS, room ? 130 : 30, 91);
    putProp(c, PROP_DIYAS, 300, 91);
  }
  if (d & DECO_EGGS) {
    putProp(c, PROP_EGGS, room ? 140 : 40, 91);
    putProp(c, PROP_EGGS, 300, 91);
  }
  if (d & DECO_CLOVER) {
    putProp(c, PROP_CLOVER, room ? 140 : 24, 92);
    putProp(c, PROP_CLOVER, 300, 92);
  }
  if (d & DECO_POT) putProp(c, PROP_POTGOLD, room ? 160 : 236, 90);
  if (d & DECO_CAKE) putProp(c, PROP_CAKE, 236, 90);
  if (info.room == ROOM_BEDROOM) {
    for (int k = mateCount(); k > 0; k--) putProp(c, PROP_PETBED_BACK, sceneBedX(k), 92);
    putProp(c, PROP_PETBED_BACK, PETBED_X, 92);
  }
  if (bowl) putProp(c, skinPerson(petSkin()) ? PROP_BENTO : PROP_BOWL, 280, 92);  // people get a bento, not kibble
  if (can) putProp(c, PROP_CAN, 309, 80);
}

void sceneBandFront(const Canvas &c, uint32_t now) {
  if (info.fx & FX_COLORS) drawPuffs(c, now);
  if (info.fx & FX_HEARTS)
    for (int i = 0; i < 6; i++) {
      const float y = BAND_H - fmodf(now / 1000.0f * 16 + i * 31, BAND_H + 20);
      const float x = 20 + i * 52 + sinf(now / 600.0f + i) * 6;
      drawHeartOutlined(c, (int)x, (int)y, 1, C_PINK);
    }
  if (room) return;
  sceneRainImpl(c, now);
}

namespace {
void sceneRainImpl(const Canvas &c, uint32_t now) {
  static uint32_t last = 0;
  const float dt = last ? min(0.1f, (now - last) / 1000.0f) : 0;
  last = now;
  if (info.fx & (FX_RAIN | FX_STORM)) {
    if (!dropsReady) resetDrops();
    const uint16_t col = swap16(rgb(175, 200, 240));
    for (auto &d : drops) {
      d.y += d.v * dt;
      d.x += d.v * 0.12f * dt;
      if (d.y > BAND_H) d = {(float)random(-20, SCREEN_W), (float)-random(4, 60), d.v};
      c.block((int)d.x, (int)d.y, 2, 6, col);
    }
  } else if (info.fx & FX_SNOW) {
    if (!dropsReady) resetDrops();
    const uint16_t col = swap16(rgb(250, 252, 255));
    for (int i = 0; i < 32; i++) {
      Drop &d = drops[i];
      d.y += (d.v * 0.15f) * dt;
      d.x += sinf((now + i * 500) / 700.0f) * 10 * dt;
      if (d.y > BAND_H) d = {(float)random(0, SCREEN_W), (float)-random(4, 40), d.v};
      c.block((int)d.x, (int)d.y, 2, 2, col);
    }
  } else {
    dropsReady = false;
  }
}
}  // namespace
