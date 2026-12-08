#include "settings.h"

#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <string.h>
#include <time.h>
#include "defaults.h"
#include "theme.h"

Settings cfg;

namespace {

// A setting is saved only while it differs from the build's default, so a newer build's
// default still reaches anything she never changed.
void getStr(Preferences &p, const char *key, char *out, size_t n, const char *def) {
  snprintf(out, n, "%s", p.isKey(key) ? p.getString(key).c_str() : def);
}
void putStr(Preferences &p, const char *key, const char *v, const char *def) {
  if (strcmp(v, def)) p.putString(key, v);
  else p.remove(key);
}
uint16_t getNum(Preferences &p, const char *key, uint16_t def) { return p.isKey(key) ? p.getUShort(key, def) : def; }
void putNum(Preferences &p, const char *key, uint16_t v, uint16_t def) {
  if (v != def) p.putUShort(key, v);
  else p.remove(key);
}

constexpr uint8_t HOLIDAYS_DEFAULT =
    (HOLIDAYS_CATHOLIC ? HOL_CATHOLIC : 0) | (HOLIDAYS_MEXICAN ? HOL_MEXICAN : 0) | (HOLIDAYS_INDIAN ? HOL_INDIAN : 0);

void pointDates() {
  dates.since = cfg.since;
  dates.birthday = cfg.birthday;
  dates.countdown = cfg.countdown;
  dates.countdownName = cfg.countdownName;
  dates.herName = cfg.owner;
  dates.nicknames = cfg.nicks;
}

}  // namespace

void settingsLoad() {
  Preferences p;
  p.begin("cfg", true);
  cfg.bed = getNum(p, "bed", SLEEP_HOUR * 60) % 1440;
  cfg.wake = getNum(p, "wake", WAKE_HOUR * 60) % 1440;
  cfg.night = getNum(p, "night", NM_DIM) % NM_COUNT;
  cfg.bright = getNum(p, "bright", BR_AUTO) % BR_COUNT;
  cfg.scene = getNum(p, "scene", SC_AUTO) % SC_COUNT;
  cfg.friends = getNum(p, "friends", 1);
  cfg.talk = getNum(p, "talk", BUBBLE_LANGUAGES) % TALK_COUNT;
  cfg.es = getNum(p, "es", BUBBLES_SPANISH) & 3;
  cfg.hi = getNum(p, "hi", BUBBLES_HINDI) & 3;
  cfg.cravings = getNum(p, "crave", CRAVINGS);
  cfg.flip = getNum(p, "flip", SCREEN_FLIP);
  cfg.glow = getNum(p, "glow", GLOW) % GL_COUNT;
  cfg.speaker = getNum(p, "speaker", SPEAKER);
  cfg.sound = getNum(p, "sound", SOUNDS) % SND_COUNT;
  cfg.glowHol = getNum(p, "glowHol", GLOW_HOLIDAYS);
  cfg.ntfyOn = getNum(p, "ntfyOn", 1);
  cfg.otaAuto = getNum(p, "otaAuto", 1);
  getStr(p, "owner", cfg.owner, sizeof cfg.owner, HER_NAME);
  getStr(p, "nicks", cfg.nicks, sizeof cfg.nicks, HER_NICKNAMES);
  getStr(p, "city", cfg.city, sizeof cfg.city, SKYLINE_CITY);
  getStr(p, "since", cfg.since, sizeof cfg.since, TOGETHER_SINCE);
  getStr(p, "bday", cfg.birthday, sizeof cfg.birthday, BIRTHDAY);
  getStr(p, "cd", cfg.countdown, sizeof cfg.countdown, COUNTDOWN_DATE);
  getStr(p, "cdName", cfg.countdownName, sizeof cfg.countdownName, COUNTDOWN_NAME);
  getStr(p, "lat", cfg.lat, sizeof cfg.lat, WEATHER_LAT);
  getStr(p, "lon", cfg.lon, sizeof cfg.lon, WEATHER_LON);
  getStr(p, "place", cfg.place, sizeof cfg.place, PLACE_NAME);
  getStr(p, "tz", cfg.tz, sizeof cfg.tz, TZ_POSIX);
  getStr(p, "tzName", cfg.tzName, sizeof cfg.tzName, "");
  cfg.h24 = getNum(p, "h24", USE_24_HOUR);
  cfg.fahrenheit = getNum(p, "fahr", USE_FAHRENHEIT);
  cfg.holidays = getNum(p, "hol", HOLIDAYS_DEFAULT);
  getStr(p, "ntfySrv", cfg.ntfyServer, sizeof cfg.ntfyServer, NTFY_SERVER);
  getStr(p, "ntfyTopic", cfg.ntfyTopic, sizeof cfg.ntfyTopic, NTFY_TOPIC);
  getStr(p, "ntfyReply", cfg.ntfyReply, sizeof cfg.ntfyReply, NTFY_REPLY_TOPIC);
  getStr(p, "ntfyTok", cfg.ntfyToken, sizeof cfg.ntfyToken, NTFY_TOKEN);
  getStr(p, "otaUrl", cfg.otaUrl, sizeof cfg.otaUrl, OTA_URL);
  getStr(p, "otaTok", cfg.otaToken, sizeof cfg.otaToken, OTA_TOKEN);
  getStr(p, "hCode", cfg.houseCode, sizeof cfg.houseCode, HOUSE_CODE);
  cfg.housePals = getNum(p, "hPals", HOUSE_PALS) % 3;
  cfg.houseSpot = getNum(p, "hSpot", 0) % 5;
  cfg.houseSet = getNum(p, "hSet", 1);
  cfg.houseLet = getNum(p, "hLet", 1);
  cfg.houseAlarm = getNum(p, "hAlarm", 1);
  cfg.houseOff = getNum(p, "hOff", 1);
  p.end();
  pointDates();
}

void settingsSave() {
  Preferences p;
  p.begin("cfg", false);
  putNum(p, "bed", cfg.bed, SLEEP_HOUR * 60);
  putNum(p, "wake", cfg.wake, WAKE_HOUR * 60);
  putNum(p, "night", cfg.night, NM_DIM);
  putNum(p, "bright", cfg.bright, BR_AUTO);
  putNum(p, "scene", cfg.scene, SC_AUTO);
  putNum(p, "friends", cfg.friends, 1);
  putNum(p, "talk", cfg.talk, BUBBLE_LANGUAGES);
  putNum(p, "es", cfg.es, BUBBLES_SPANISH);
  putNum(p, "hi", cfg.hi, BUBBLES_HINDI);
  putNum(p, "crave", cfg.cravings, CRAVINGS);
  putNum(p, "flip", cfg.flip, SCREEN_FLIP);
  putNum(p, "glow", cfg.glow, GLOW);
  putNum(p, "speaker", cfg.speaker, SPEAKER);
  putNum(p, "sound", cfg.sound, SOUNDS);
  putNum(p, "glowHol", cfg.glowHol, GLOW_HOLIDAYS);
  putNum(p, "ntfyOn", cfg.ntfyOn, 1);
  putNum(p, "otaAuto", cfg.otaAuto, 1);
  putStr(p, "owner", cfg.owner, HER_NAME);
  putStr(p, "nicks", cfg.nicks, HER_NICKNAMES);
  putStr(p, "city", cfg.city, SKYLINE_CITY);
  putStr(p, "since", cfg.since, TOGETHER_SINCE);
  putStr(p, "bday", cfg.birthday, BIRTHDAY);
  putStr(p, "cd", cfg.countdown, COUNTDOWN_DATE);
  putStr(p, "cdName", cfg.countdownName, COUNTDOWN_NAME);
  putStr(p, "lat", cfg.lat, WEATHER_LAT);
  putStr(p, "lon", cfg.lon, WEATHER_LON);
  putStr(p, "place", cfg.place, PLACE_NAME);
  putStr(p, "tz", cfg.tz, TZ_POSIX);
  putStr(p, "tzName", cfg.tzName, "");
  putNum(p, "h24", cfg.h24, USE_24_HOUR);
  putNum(p, "fahr", cfg.fahrenheit, USE_FAHRENHEIT);
  putNum(p, "hol", cfg.holidays, HOLIDAYS_DEFAULT);
  putStr(p, "ntfySrv", cfg.ntfyServer, NTFY_SERVER);
  putStr(p, "ntfyTopic", cfg.ntfyTopic, NTFY_TOPIC);
  putStr(p, "ntfyReply", cfg.ntfyReply, NTFY_REPLY_TOPIC);
  putStr(p, "ntfyTok", cfg.ntfyToken, NTFY_TOKEN);
  putStr(p, "otaUrl", cfg.otaUrl, OTA_URL);
  putStr(p, "otaTok", cfg.otaToken, OTA_TOKEN);
  putStr(p, "hCode", cfg.houseCode, HOUSE_CODE);
  putNum(p, "hPals", cfg.housePals, HOUSE_PALS);
  putNum(p, "hSpot", cfg.houseSpot, 0);
  putNum(p, "hSet", cfg.houseSet, 1);
  putNum(p, "hLet", cfg.houseLet, 1);
  putNum(p, "hAlarm", cfg.houseAlarm, 1);
  putNum(p, "hOff", cfg.houseOff, 1);
  p.end();
  pointDates();
}

// Everything in "cfg": the settings, the card's thank-you, the jackpot count, the saved clock.
void settingsReset() {
  Preferences p;
  p.begin("cfg", false);
  p.clear();
  p.end();
  settingsLoad();
  settingsApplyTime();
}

void settingsApplyTime() {
  setenv("TZ", cfg.tz, 1);
  tzset();
  if (WiFi.isConnected()) configTzTime(cfg.tz, "pool.ntp.org", "time.nist.gov");
}

bool inNight(int m) {
  return cfg.bed > cfg.wake ? (m >= cfg.bed || m < cfg.wake) : (m >= cfg.bed && m < cfg.wake);
}
