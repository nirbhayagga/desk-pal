// Holidays and your own special days: what the pet wears, what's on the grass, what's in the sky.
#pragma once
#include <stdint.h>
#include <time.h>

enum Hat : uint8_t { HAT_NONE, HAT_SANTA, HAT_WITCH, HAT_PARTY, HAT_HEARTS, HAT_LEPRECHAUN, HAT_BUNNY, HAT_FLOWERS };
enum : uint16_t {
  DECO_TREE = 1, DECO_GIFTS = 2, DECO_PUMPKIN = 4, DECO_CAKE = 8, DECO_EGGS = 16, DECO_CLOVER = 32, DECO_POT = 64,
  DECO_LANTERNS = 128, DECO_DIYAS = 256, DECO_MARIGOLDS = 512, DECO_PAPEL = 1024, DECO_PINATA = 2048
};
enum : uint16_t {
  FX_RAIN = 1, FX_SNOW = 2, FX_STORM = 4, FX_FIREWORKS = 8, FX_BATS = 16, FX_HEARTS = 32, FX_RAINBOW = 64,
  FX_COLORS = 128, FX_KITES = 256, FX_DRONES = 512
};
// Pictures the Sphere plays. The first five take turns every day; a Theme mixes in the others.
enum SphereImg : uint8_t {
  // every day, taking turns
  SPH_EYE, SPH_EARTH, SPH_SMILEY, SPH_MOON, SPH_BALL, SPH_CHIP, SPH_ROULETTE, SPH_DONUT, SPH_BEACH, SPH_FISH,
  // the holidays' own (Theme.sphere bits)
  SPH_HEART, SPH_PUMPKIN, SPH_ORNAMENT, SPH_DISCO, SPH_CAN, SPH_CLOVER, SPH_EGG, SPH_LANTERN, SPH_RANGOLI, SPH_HOLI,
  SPH_SKULL, SPH_GLOBE, SPH_FLAG_US, SPH_FLAG_MX, SPH_FLAG_IN, SPH_COUNT
};
constexpr int SPH_EVERYDAY = 10;
static_assert(SPH_COUNT <= 32, "Theme.sphere is 32 bits");
// The High Roller's night lights: a rainbow, or the holiday's colors.
enum Rim : uint8_t {
  RIM_RAINBOW, RIM_NEWYEAR, RIM_XMAS, RIM_HALLOWEEN, RIM_LOVE, RIM_IRISH, RIM_EASTER, RIM_LUNAR, RIM_USA, RIM_DIWALI,
  RIM_INDIA, RIM_MEXICO, RIM_MUERTOS, RIM_MARDI
};
enum Season : uint8_t { SEASON_NONE, SEASON_SPRING, SEASON_SUMMER, SEASON_FALL, SEASON_WINTER };
enum Special : uint8_t { SP_NONE, SP_BIRTHDAY, SP_ANNIVERSARY };  // days with a card she taps to close
enum DroneShow : uint8_t { DS_NONE, DS_NEWYEAR, DS_LOVE, DS_BIRTHDAY, DS_STARS };  // what the drones draw (FX_DRONES)

struct Theme {
  Hat hat = HAT_NONE;
  uint16_t deco = 0, fx = 0;
  uint32_t sphere = 0;  // 1 << SphereImg: holiday pictures for the Sphere
  Rim rim = RIM_RAINBOW;
  Season season = SEASON_NONE;
  Special special = SP_NONE;
  int years = 0;            // on the anniversary
  uint8_t drones = DS_NONE; // FX_DRONES: the show's pictures
  int droneNum = 0;         // and a number the drones spell (the new year, the years together), or 0
  bool party = false;       // the pet celebrates now and then
  bool holiday = false;     // friends come over for a little party now and then
  bool snowGround = false;
  uint8_t culture = 0;      // HOL_MEXICAN / HOL_INDIAN: one of their holidays is today (more bubbles in that language)
  // Take turns under the counter. Spanish greetings use code page 437 for the accents
  // (0xA1 is í), which is what the screen's built-in font draws.
  char greeting[40] = "", greeting2[40] = "";
};

Theme themeFor(const tm &t);

// Your dates, from the settings (settingsLoad points these at them). The serial "demo" command
// swaps in made-up ones (in memory only), so screenshots don't give the real ones away.
struct Dates {
  const char *since, *countdown, *countdownName, *birthday, *herName, *nicknames;
};
extern Dates dates;

// Calendar days since 1970-01-01, so day counts never shift with daylight saving time.
long dayNumber(const tm &t);
bool parseDate(const char *s, long &days);  // "YYYY-MM-DD"
