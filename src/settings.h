// Everything she can change on the device (the Settings pages and the phone page), kept across
// restarts. Each one starts from the build's default (defaults.h) until she changes it.
#pragma once
#include <stdint.h>

enum NightMode : uint8_t { NM_DIM, NM_CLOCK, NM_OFF, NM_COUNT };       // what the screen does at night
enum BrightMode : uint8_t { BR_AUTO, BR_LOW, BR_MED, BR_HIGH, BR_COUNT };  // auto follows the light sensor
enum SceneMode : uint8_t { SC_AUTO, SC_SHUFFLE, SC_OUTSIDE, SC_LIVING, SC_BEDROOM, SC_DINING, SC_GAME, SC_KITCHEN, SC_COUNT };
enum TalkMode : uint8_t { TALK_OFF, TALK_EN, TALK_MIX, TALK_COUNT };  // speech bubbles; MIX adds Spanish and Hindi
enum GlowMode : uint8_t { GL_OFF, GL_PINK, GL_WARM, GL_BLUE, GL_PURPLE, GL_RAINBOW, GL_COUNT };  // the light on the back
enum SoundMode : uint8_t { SND_OFF, SND_QUIET, SND_NORMAL, SND_LOUD, SND_COUNT };  // the board's speaker (sound.h)
enum HolidayGroup : uint8_t { HOL_CATHOLIC = 1, HOL_MEXICAN = 2, HOL_INDIAN = 4 };

struct Settings {
  uint16_t bed = 23 * 60, wake = 7 * 60;  // minutes after midnight
  uint8_t night = NM_DIM, bright = BR_AUTO, scene = SC_AUTO;
  bool friends = true;    // other pets drop by
  uint8_t talk = TALK_EN;
  uint8_t es = 3, hi = 2;  // Spanish and Hindi when mixed: 0 never, 1 its holidays, 2 sometimes, 3 often
  bool cravings = true;    // now and then a pal wants a dish or a drink
  bool flip = false;       // the picture upside down
  uint8_t glow = GL_OFF;
  bool speaker = false;    // there's one in the board's plug
  uint8_t sound = SND_NORMAL;
  bool glowHol = true;     // on a holiday, the glow has its colors
  char owner[13] = "";    // her name
  char nicks[64] = "";    // more names for her, with commas between (talk.h herNameFor)
  // Dates: YYYY-MM-DD, the birthday MM-DD; "" for none.
  char since[11] = "", birthday[6] = "", countdown[11] = "", countdownName[24] = "";
  // Where she is: weather, sunrise and sunset, and the clock's time zone (POSIX form).
  char lat[12] = "", lon[12] = "", place[32] = "", tz[64] = "", tzName[40] = "";  // tzName: "America/Los_Angeles"
  bool fahrenheit = true;
  bool h24 = false;       // 18:30, not 6:30 PM
  char city[24] = "";     // the skyline: "" the nearest to the place, or a city's name (defaults.h SKYLINE_CITY)
  uint8_t holidays = 0;   // HolidayGroup bits
  // Messages (ntfy) and updates; "" turns them off. ntfyOn pauses messages without forgetting them.
  bool ntfyOn = true;
  char ntfyServer[64] = "", ntfyTopic[48] = "", ntfyReply[48] = "", ntfyToken[48] = "";
  char otaUrl[96] = "", otaToken[64] = "";
  bool otaAuto = true;  // the nightly update; off leaves only Check for updates on the phone page
  // Other Desk Pals in the same house (house.h): the code they all have ("": there's only this one),
  // and what they share. All but the code and its place are the same on all of them.
  char houseCode[21] = "";
  uint8_t housePals = 0;    // house.h PalMode
  uint8_t houseSpot = 0;    // this one's place from the left, 1 to 4; 0: in the order they joined
  bool houseSet = true, houseLet = true, houseAlarm = true, houseOff = true;  // settings, letters, reminders, screens off
};
extern Settings cfg;

void settingsLoad();
void settingsSave();
void settingsReset();       // back to the build's defaults (serial "reset settings")
void settingsApplyTime();   // after the time zone changes: the clock, and the time server if online
bool inNight(int minute);   // between bedtime and wake-up
