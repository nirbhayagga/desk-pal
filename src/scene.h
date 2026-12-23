// The background: a pixel sky that follows the sun and the weather, the Las Vegas skyline,
// the grass (or a room with a window onto the Strip), holiday decorations, and the moving
// parts (rain, snow, fireworks, bats, kites, planes, the Bellagio fountains, the sign's bulbs).
// Everything is drawn in 2x2 "logical" pixels, the same grid as the pets.
#pragma once
#include <TFT_eSPI.h>
#include <stdint.h>
#include "draw.h"
#include "theme.h"

constexpr int SCREEN_W = 320;
constexpr int BAND_Y = 146;  // the animated strip at the bottom; everything above is redrawn only on changes
constexpr int BAND_H = 94;
constexpr int GROUND_Y = 226;  // top of the grass

enum Wx : uint8_t { WX_UNKNOWN, WX_CLEAR, WX_PARTLY, WX_CLOUDY, WX_FOG, WX_RAIN, WX_SNOW, WX_STORM };
Wx wxKind(int code);  // WMO weather code, as Open-Meteo returns it (-1 = unknown)

enum Room : uint8_t { ROOM_OUTSIDE, ROOM_LIVING, ROOM_BEDROOM, ROOM_DINING, ROOM_GAME, ROOM_KITCHEN, ROOM_COUNT };

struct SkyInfo {
  int minute = 720;  // minutes after midnight
  int sunrise = 390, sunset = 1050;
  int code = -1;     // WMO weather code
  float moon = 0;    // moon phase: 0 new, 0.5 full
  int seed = 0;      // varies the clouds from day to day
  uint16_t deco = 0, fx = 0;  // theme.h flags
  uint32_t sphere = 0;        // extra Sphere pictures, 1 << SphereImg
  Rim rim = RIM_RAINBOW;
  Season season = SEASON_NONE;
  Room room = ROOM_OUTSIDE;
  bool snowGround = false;
  uint8_t drones = 0;  // theme.h DroneShow (with FX_DRONES)
  int droneNum = 0;
};

void sceneBegin();                 // allocates the band's background; call before Wi-Fi
void sceneSet(const SkyInfo &s);   // recolors everything and redraws the band's background
bool sceneRimColor(Rim r, int k, uint8_t rgb[3]);  // a holiday's three colors; false: it has none (RIM_RAINBOW)
void sceneSetCity(int idx);        // the skyline: -1 Las Vegas (built in), else a city in the asset pack
int sceneCity();
bool sceneDay();                   // the sun is up
bool sceneIndoors();
int sceneBedX(int which = 0);                   // the middle of the pet's bed on screen, or -1 (only the bedroom has one)
int sceneGameX();                  // where the pet stands to play (the game room), or -1
// Messages a plane tows across the sky now and then (pointers kept; at most 4).
void sceneSetBanners(const char *const *lines, int n, bool special);  // special: her birthday, the anniversary
void sceneSkyTest(int what);       // serial "sky N": 0 banner, 1 blimp, 2 balloons, 3 shooting star, 4 drones on/off
void scenePaint(const Canvas &c, int y0);  // the still scene for screen rows y0..y0+c.h (y0 even)
// The band, back to front: background, decorations, sky effects; then the pets; then rain and snow.
void sceneBandBack(TFT_eSprite &band, uint32_t now, bool bowl, bool can);
void sceneBandFront(const Canvas &c, uint32_t now);
void sceneBedFront(const Canvas &c, int x);  // the blanket, over a pet asleep in its bed
void sceneShowSphere(int img);  // hold one Sphere picture (for testing); -1 goes back to taking turns
void sceneFountains(uint32_t now);  // the Bellagio fountains put on a show (outdoors)
bool sceneFountainsOn(uint32_t now);
