#include "portal.h"
#include "pack.h"
#include "ota.h"
#include "reminders.h"
#include "theme.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <DNSServer.h>
#include <HTTPClient.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_random.h>
#include "app.h"
#include "build_info.h"
#include "defaults.h"
#include "house.h"
#include "net.h"
#include "pet.h"
#include "settings.h"
#include "sound.h"
#include "setup_page.h"
#include "skins.h"
#include "text.h"

namespace {

WebServer *server = nullptr;
DNSServer dns;
bool running = false, lanOK = false, saved = false;
uint32_t idleUntil = 0, stopAt = 0;
char pw[13] = "", qr[96] = "";
constexpr uint32_t IDLE_MS = 10 * 60 * 1000UL;

// Only phones on the board's own network; everything else gets nothing.
bool fromPhone() {
  if (lanOK) return true;
  return server->client().localIP() == WiFi.softAPIP();
}

bool guard() {
  if (fromPhone()) {
    idleUntil = millis() + IDLE_MS;
    return true;
  }
  server->send(403, "text/plain", "");
  return false;
}

void sendJson(const JsonDocument &doc) {
  String out;
  serializeJson(doc, out);
  server->sendHeader("Cache-Control", "no-store");
  server->send(200, "application/json", out);
}

void fail(const char *why) {
  JsonDocument d;
  d["ok"] = false;
  d["error"] = why;
  sendJson(d);
}

// Settings text is stored as the screen draws it; the page gets UTF-8.
String utf8(const char *screen) {
  char b[64];
  toUtf8(screen, b, sizeof b);
  return String(b);
}

void handlePage() {
  if (!guard()) return;
  server->sendHeader("Content-Encoding", "gzip");
  server->sendHeader("Cache-Control", "no-store");
  server->send_P(200, "text/html", (const char *)SETUP_PAGE, SETUP_PAGE_LEN);
}

void buildState(JsonDocument &d) {
  d["device"] = DEVICE_NAME;
  d["version"] = FW_VERSION;
#ifdef DESKTOP
  d["desktop"] = true;  // the page leaves out Wi-Fi and updates
#endif
  d["soda"] = SODA_CAP;
  d["name"] = utf8(cfg.owner);
  d["nicks"] = utf8(cfg.nicks);
  d["since"] = cfg.since;
  d["bday"] = cfg.birthday;
  d["cd"] = cfg.countdown;
  d["cdName"] = utf8(cfg.countdownName);
  d["place"] = utf8(cfg.place);
  d["lat"] = cfg.lat;
  d["lon"] = cfg.lon;
  d["tz"] = cfg.tz;
  d["tzName"] = cfg.tzName;
  d["fahr"] = cfg.fahrenheit;
  d["h24"] = cfg.h24;
  d["city"] = cfg.city;
  JsonArray cities = d["cities"].to<JsonArray>();  // the skylines there are
  cities.add("Las Vegas");
  for (int i = 0; i < assets::cities(); i++) cities.add(assets::city(i).name);
  d["bed"] = cfg.bed;
  d["wake"] = cfg.wake;
  d["night"] = cfg.night;
  d["bright"] = cfg.bright;
  d["lightSensor"] = (bool)HAS_LIGHT_SENSOR;  // without one, Auto is "Normal"
  d["scene"] = cfg.scene;
  d["friends"] = cfg.friends;
  d["talk"] = cfg.talk;
  d["es"] = cfg.es;
  d["hi"] = cfg.hi;
  d["crave"] = cfg.cravings;
  d["flip"] = cfg.flip;
  d["backLight"] = (bool)HAS_BACK_LIGHT;
  d["glow"] = cfg.glow;
  d["glowHol"] = cfg.glowHol;
  d["speaker"] = cfg.speaker;
  d["sound"] = cfg.sound;
  d["hol"] = cfg.holidays;
  d["ntfyOn"] = cfg.ntfyOn;
  d["ntfySrv"] = cfg.ntfyServer;
  d["ntfyTopic"] = cfg.ntfyTopic;
  d["ntfyReply"] = cfg.ntfyReply;
  d["ntfyTok"] = cfg.ntfyToken[0] != 0;  // tokens are never sent back, only whether one is set
  d["otaUrl"] = cfg.otaUrl;
  d["otaTok"] = cfg.otaToken[0] != 0;
  d["otaOn"] = ota::enabled();
  d["otaAuto"] = cfg.otaAuto;
  d["otaMsg"] = ota::lastMessage();
  d["otaSeq"] = ota::checks();
  d["otaLink"] = ota::releaseUrl();
  d["clock"] = clockKnown() ? (long long)time(nullptr) : 0;
  JsonArray pets = d["pets"].to<JsonArray>();
  for (int i = 0; i < skinCount(); i++) {
    JsonObject p = pets.add<JsonObject>();
    p["kind"] = skinName(i);
    p["nick"] = skinNick(i);
    p["group"] = skinGroup(i);
    p["name"] = utf8(petCustomName(i));
    p["calls"] = utf8(petCallsHer(i));
    p["home"] = petLivesHere(i);
    p["visit"] = petVisits(i);
    JsonArray w = p["with"].to<JsonArray>();  // who it lives with
    int m[2];
    for (int k = 0, n = petMates(i, m); k < n; k++) w.add(m[k]);
  }
  portal::buildReminders(d);
  d["house"] = cfg.houseCode;
  d["houseMsg"] = house::status();
  d["housePals"] = cfg.housePals;
  d["houseSpot"] = cfg.houseSpot;
  d["houseSet"] = cfg.houseSet;
  d["houseLet"] = cfg.houseLet;
  d["houseAlarm"] = cfg.houseAlarm;
  d["houseOff"] = cfg.houseOff;
  JsonObject w = d["wifi"].to<JsonObject>();
  w["online"] = net::online();
  w["status"] = net::status();
  JsonArray nets = w["saved"].to<JsonArray>();
  for (int i = 0; i < net::count(); i++) nets.add(net::ssid(i));
}

void handleState() {
  if (!guard()) return;
  JsonDocument d;
  buildState(d);
  sendJson(d);
}

// Copies a text field if the page sent it, converted for the screen.
bool takeText(JsonDocument &in, const char *key, char *out, size_t n) {
  if (!in[key].is<const char *>()) return false;
  char b[64];
  toScreen(in[key].as<const char *>(), b, sizeof b);
  if (!strcmp(b, out)) return false;
  snprintf(out, n, "%s", b);
  return true;
}

// Fields with a fixed shape: only these characters, at most n-1 of them.
bool takeRaw(JsonDocument &in, const char *key, char *out, size_t n, const char *allowed) {
  if (!in[key].is<const char *>()) return false;
  const char *v = in[key].as<const char *>();
  if (strlen(v) >= n || strspn(v, allowed) != strlen(v) || !strcmp(v, out)) return false;
  snprintf(out, n, "%s", v);
  return true;
}

bool dateOK(const char *s, bool monthDay) {
  int y = 0, m = 0, d = 0;
  if (!s[0]) return true;
  if (monthDay) return strlen(s) == 5 && sscanf(s, "%2d-%2d", &m, &d) == 2 && m >= 1 && m <= 12 && d >= 1 && d <= 31;
  return strlen(s) == 10 && sscanf(s, "%4d-%2d-%2d", &y, &m, &d) == 3 && y > 1900 && m >= 1 && m <= 12 && d >= 1 && d <= 31;
}

// Applies what the page sent (or, phone false, the other board); nullptr if it worked, or what to tell her.
const char *applySave(JsonDocument &in, bool phone = true) {
  const char *DIGITS = "0123456789-";
  const char *URLCH = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-._~:/?#[]@!$&'()*+,;=%";
  const char *TOKEN = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-._~+/=";
  // A date sent in the wrong shape is an error, not something to skip quietly.
  for (const char *k : {"since", "cd", "bday"})
    if (in[k].is<const char *>() && !dateOK(in[k].as<const char *>(), !strcmp(k, "bday"))) return "One of the dates looks off.";
  Settings old = cfg;
  takeText(in, "name", cfg.owner, sizeof cfg.owner);
  takeText(in, "nicks", cfg.nicks, sizeof cfg.nicks);
  takeRaw(in, "since", cfg.since, sizeof cfg.since, DIGITS);
  takeRaw(in, "bday", cfg.birthday, sizeof cfg.birthday, DIGITS);
  takeRaw(in, "cd", cfg.countdown, sizeof cfg.countdown, DIGITS);
  takeText(in, "cdName", cfg.countdownName, sizeof cfg.countdownName);
  if (!dateOK(cfg.since, false) || !dateOK(cfg.birthday, true) || !dateOK(cfg.countdown, false)) {
    cfg = old;
    return "One of the dates looks off.";
  }
  bool place = takeText(in, "place", cfg.place, sizeof cfg.place);
  place |= takeRaw(in, "lat", cfg.lat, sizeof cfg.lat, "0123456789.-");
  place |= takeRaw(in, "lon", cfg.lon, sizeof cfg.lon, "0123456789.-");
  bool tz = takeRaw(in, "tz", cfg.tz, sizeof cfg.tz, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789<>+-,.:/");
  takeRaw(in, "tzName", cfg.tzName, sizeof cfg.tzName, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_+-/");
  if (in["city"].is<const char *>()) {
    const char *c = in["city"];
    if (!portal::cityKnown(c)) {
      cfg = old;
      return "That skyline isn't on this clock.";
    }
    snprintf(cfg.city, sizeof cfg.city, "%s", c);
  }
  if (in["fahr"].is<bool>() && in["fahr"].as<bool>() != cfg.fahrenheit) {
    cfg.fahrenheit = in["fahr"];
    place = true;
  }
  if (in["bed"].is<int>()) cfg.bed = constrain(in["bed"].as<int>(), 0, 1439);
  if (in["wake"].is<int>()) cfg.wake = constrain(in["wake"].as<int>(), 0, 1439);
  if (in["night"].is<int>()) cfg.night = constrain(in["night"].as<int>(), 0, NM_COUNT - 1);
  if (in["bright"].is<int>()) cfg.bright = constrain(in["bright"].as<int>(), 0, BR_COUNT - 1);
  if (in["scene"].is<int>()) cfg.scene = constrain(in["scene"].as<int>(), 0, SC_COUNT - 1);
  if (in["friends"].is<bool>()) cfg.friends = in["friends"];
  if (in["crave"].is<bool>()) cfg.cravings = in["crave"];
  if (in["flip"].is<bool>()) cfg.flip = in["flip"];
  if (in["glow"].is<int>()) cfg.glow = constrain(in["glow"].as<int>(), 0, GL_COUNT - 1);
  if (in["h24"].is<bool>()) cfg.h24 = in["h24"];
  if (in["speaker"].is<bool>()) cfg.speaker = in["speaker"];
  if (in["sound"].is<int>()) cfg.sound = constrain(in["sound"].as<int>(), 0, SND_COUNT - 1);
  if (in["glowHol"].is<bool>()) cfg.glowHol = in["glowHol"];
  if (in["ntfyOn"].is<bool>()) cfg.ntfyOn = in["ntfyOn"];
  if (in["otaAuto"].is<bool>()) cfg.otaAuto = in["otaAuto"];
  if (in["talk"].is<int>()) cfg.talk = constrain(in["talk"].as<int>(), 0, TALK_COUNT - 1);
  if (in["es"].is<int>()) cfg.es = constrain(in["es"].as<int>(), 0, 3);
  if (in["hi"].is<int>()) cfg.hi = constrain(in["hi"].as<int>(), 0, 3);
  if (in["hol"].is<int>()) cfg.holidays = in["hol"].as<int>() & (HOL_CATHOLIC | HOL_MEXICAN | HOL_INDIAN);
  takeRaw(in, "ntfySrv", cfg.ntfyServer, sizeof cfg.ntfyServer, URLCH);
  takeRaw(in, "ntfyTopic", cfg.ntfyTopic, sizeof cfg.ntfyTopic, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-");
  takeRaw(in, "ntfyReply", cfg.ntfyReply, sizeof cfg.ntfyReply, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-");
  takeRaw(in, "ntfyTok", cfg.ntfyToken, sizeof cfg.ntfyToken, TOKEN);
  takeRaw(in, "otaUrl", cfg.otaUrl, sizeof cfg.otaUrl, URLCH);
  takeRaw(in, "otaTok", cfg.otaToken, sizeof cfg.otaToken, TOKEN);
  for (const char *u : {cfg.ntfyServer, cfg.otaUrl})
    if (u[0] && strncmp(u, "https://", 8) && strncmp(u, "http://", 7)) {
      cfg = old;
      return "Server addresses start with https://";
    }
  if (in["house"].is<const char *>() && !house::codeOK(in["house"], cfg.houseCode, sizeof cfg.houseCode)) {
    cfg = old;
    return "A house code is 8 to 20 letters and numbers.";
  }
  if (in["housePals"].is<int>()) cfg.housePals = constrain(in["housePals"].as<int>(), 0, house::PALS_COUNT - 1);
  if (in["houseSpot"].is<int>()) cfg.houseSpot = constrain(in["houseSpot"].as<int>(), 0, 4);
  if (in["houseSet"].is<bool>()) cfg.houseSet = in["houseSet"];
  if (in["houseLet"].is<bool>()) cfg.houseLet = in["houseLet"];
  if (in["houseAlarm"].is<bool>()) cfg.houseAlarm = in["houseAlarm"];
  if (in["houseOff"].is<bool>()) cfg.houseOff = in["houseOff"];
  if (in["pets"].is<JsonArray>()) {  // [{name, calls, home, visit, with}], in the pack's order; left out: as it is
    JsonArray pets = in["pets"];
    uint64_t home = 0, visit = 0;
    for (int i = 0; i < (int)pets.size() && i < skinCount() && i < 64; i++) {
      if (pets[i]["home"] | petLivesHere(i)) home |= 1ULL << i;
      if (pets[i]["visit"] | petVisits(i)) visit |= 1ULL << i;
    }
    if (!home) {
      cfg = old;
      return "Pick at least one pal to live here.";
    }
    for (int i = 0; i < (int)pets.size() && i < skinCount(); i++) {
      char b[24];
      if (pets[i]["calls"].is<const char *>()) {
        toScreen(pets[i]["calls"].as<const char *>(), b, sizeof b);
        petSetCallsHer(i, b);
      }
      if (!pets[i]["name"].is<const char *>()) continue;
      toScreen(pets[i]["name"].as<const char *>(), b, sizeof b);
      if (strcmp(b, petCustomName(i))) petSetName(i, b, millis());
    }
    // "with": who it lives with now, as "3,5" ("": alone). Everyone whose home changed is in the list,
    // so they all move out first and then in with the ones they named.
    int8_t with[64];
    for (int i = 0; i < 64; i++) with[i] = petMate(i);
    bool moved = false;
    for (int pass = 0; pass < 2; pass++)
      for (int i = 0; i < (int)pets.size() && i < skinCount() && i < 64; i++) {
        if (!pets[i]["with"].is<const char *>()) continue;
        moved = true;
        if (pass == 0) {
          petUnlink(with, i);
          continue;
        }
        for (const char *s = pets[i]["with"].as<const char *>(); *s;) {
          const int j = atoi(s);
          if (j >= 0 && j < skinCount()) petLink(with, i, j);
          while (*s && *s != ',') s++;
          if (*s) s++;
        }
      }
    if (moved) petSetMates(with);
    petSetSets(home, visit);
  }
  if (in["rem"].is<JsonArray>()) {  // [{t: "HH:MM", days: 0-127 (0: once), date: "YYYY-MM-DD", text, ring}]
    JsonArray in_rem = in["rem"];
    if (in_rem.size() > reminders::MAX) {
      cfg = old;
      return "That's more reminders than fit (8).";
    }
    reminders::Reminder list[reminders::MAX] = {};
    int k = 0;
    for (JsonObject o : in_rem) {
      reminders::Reminder &r = list[k];
      int h, m;
      long day;
      if (!o["t"].is<const char *>() || sscanf(o["t"].as<const char *>(), "%d:%d", &h, &m) != 2 || h < 0 || h > 23 || m < 0 || m > 59) {
        cfg = old;
        return "A reminder needs a time.";
      }
      r.minute = h * 60 + m;
      r.days = (o["days"] | 127) & 127;
      r.ring = o["ring"] | false;
      toScreen(o["text"] | "", r.text, sizeof r.text);
      char *e = r.text + strlen(r.text);  // trimmed: spaces alone aren't words
      while (e > r.text && e[-1] == ' ') *--e = 0;
      const size_t lead = strspn(r.text, " ");
      memmove(r.text, r.text + lead, strlen(r.text + lead) + 1);
      if (!r.text[0] && r.ring) snprintf(r.text, sizeof r.text, "Alarm!");
      if (!r.text[0]) {
        cfg = old;
        return "A reminder needs some words.";
      }
      if (!r.days) {
        const char *dt = o["date"] | "";
        if (!parseDate(dt, day)) {
          cfg = old;
          return "Pick a day for the one-time reminder.";
        }
        snprintf(r.date, sizeof r.date, "%s", dt);
      }
      k++;
    }
    reminders::set(list, k);
  }
  settingsSave();
  if (phone && (cfg.sound != old.sound || cfg.speaker != old.speaker)) sound::play(sound::LETTER);  // so she hears how loud that is
  if (tz) settingsApplyTime();
  // The phone's clock, when the board has no better one.
  if (phone && in["now"].is<long long>() && (!clockKnown() || !net::online())) clockSetEpoch((time_t)in["now"].as<long long>());
  appSettingsChanged(place);
  if (phone) saved = true;
  return nullptr;
}

void handleSave() {
  if (!guard()) return;
  JsonDocument in;
  if (deserializeJson(in, server->arg("plain"))) return fail("That didn't come through. Try again?");
  if (const char *err = applySave(in)) return fail(err);
  JsonDocument ok;
  ok["ok"] = true;
  sendJson(ok);
}

const char *addWifi(const char *json) {
  JsonDocument in;
  if (deserializeJson(in, json) || !in["ssid"].is<const char *>()) return "No network name.";
  const char *ssid = in["ssid"], *pass = in["pass"] | "";
  if (!ssid[0] || strlen(ssid) > 32 || strlen(pass) > 63) return "That name or password is too long.";
  net::add(ssid, pass);
  return nullptr;
}

void handleWifi() {
  if (!guard()) return;
  if (const char *err = addWifi(server->arg("plain").c_str())) return fail(err);
  JsonDocument ok;
  ok["ok"] = true;
  sendJson(ok);
}

void handleForget() {
  if (!guard()) return;
  JsonDocument in;
  if (deserializeJson(in, server->arg("plain")) || !in["i"].is<int>()) return fail("Which one?");
  net::forget(in["i"]);
  JsonDocument ok;
  ok["ok"] = true;
  sendJson(ok);
}

void handleScan() {
  if (!guard()) return;
  JsonDocument d;
  const int n = WiFi.scanComplete();
  if (n == WIFI_SCAN_FAILED) {
    WiFi.scanNetworks(true);
    d["scanning"] = true;
  } else if (n == WIFI_SCAN_RUNNING) {
    d["scanning"] = true;
  } else {
    JsonArray list = d["found"].to<JsonArray>();
    for (int i = 0; i < n && i < 20; i++) {
      bool dup = false;
      for (JsonVariant v : list) dup |= v["ssid"] == WiFi.SSID(i);
      if (dup || !WiFi.SSID(i).length()) continue;
      JsonObject o = list.add<JsonObject>();
      o["ssid"] = WiFi.SSID(i);
      o["rssi"] = WiFi.RSSI(i);
      o["open"] = WiFi.encryptionType(i) == WIFI_AUTH_OPEN;
    }
    WiFi.scanDelete();
  }
  sendJson(d);
}

// City search (Open-Meteo's geocoding, no key), through the board's own internet connection.
// Fills d["found"]; nullptr if it worked, or what to tell her.
const char *cityLookup(String q, JsonDocument &d) {
  if (!net::online()) return "Connect the board to Wi-Fi first.";
  q.trim();
  if (!q.length() || q.length() > 60) return "Type a city name.";
  String enc;
  for (char c : q) {
    if (isalnum((unsigned char)c)) enc += c;
    else {
      char h[4];
      snprintf(h, sizeof h, "%%%02X", (uint8_t)c);
      enc += h;
    }
  }
  HTTPClient http;
  http.setTimeout(6000);
  http.useHTTP10(true);  // read straight off the connection below: no chunked encoding
  http.begin("http://geocoding-api.open-meteo.com/v1/search?count=6&language=en&format=json&name=" + enc);
  const int code = http.GET();
  if (code != 200) {
    http.end();
    return "The city search didn't answer. Try again?";
  }
  JsonDocument filter;
  JsonObject f = filter["results"][0].to<JsonObject>();
  for (const char *k : {"name", "latitude", "longitude", "timezone", "country", "admin1"}) f[k] = true;
  JsonDocument got;
  const DeserializationError err = deserializeJson(got, http.getStream(), DeserializationOption::Filter(filter));
  http.end();
  if (err) return "The city search sent something odd.";
  JsonArray list = d["found"].to<JsonArray>();
  for (JsonObject r : got["results"].as<JsonArray>()) list.add(r);
  return nullptr;
}

void handleCity() {
  if (!guard()) return;
  JsonDocument d;
  if (const char *err = cityLookup(server->arg("q"), d)) return fail(err);
  sendJson(d);
}

void handleDone() {
  if (!guard()) return;
  JsonDocument ok;
  ok["ok"] = true;
  sendJson(ok);
  stopAt = millis() + 1500;  // after the answer gets out
}

void handleUpdate() {
  if (!guard()) return;
  appCheckUpdate();
  JsonDocument ok;
  ok["ok"] = true;
  sendJson(ok);
}

// Phones check for a captive portal by fetching a known page; anything unexpected sends them here.
void handleOther() {
  if (!fromPhone()) {
    server->send(404, "text/plain", "");
    return;
  }
  idleUntil = millis() + IDLE_MS;
  server->sendHeader("Location", "http://" + WiFi.softAPIP().toString() + "/");
  server->send(302, "text/plain", "");
}

}  // namespace

void portal::start(uint32_t now) {
  if (running) {
    idleUntil = now + IDLE_MS;
    return;
  }
  // A new password each time, from letters that can't be mixed up (no 0/o, 1/l/i).
  const char *ABC = "abcdefghjkmnpqrstuvwxyz23456789";
  for (int i = 0; i < 12; i++) pw[i] = ABC[esp_random() % strlen(ABC)];
  pw[12] = 0;
  String s;
  for (const char *c = DEVICE_NAME; *c; c++) {
    if (strchr("\\;,:\"", *c)) s += '\\';
    s += *c;
  }
  snprintf(qr, sizeof qr, "WIFI:T:WPA;S:%s;P:%s;;", s.c_str(), pw);
  net::hold(true);
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(DEVICE_NAME, pw);
  dns.start(53, "*", WiFi.softAPIP());
  server = new WebServer(80);
  server->on("/", HTTP_GET, handlePage);
  server->on("/api/state", HTTP_GET, handleState);
  server->on("/api/save", HTTP_POST, handleSave);
  server->on("/api/wifi", HTTP_POST, handleWifi);
  server->on("/api/forget", HTTP_POST, handleForget);
  server->on("/api/scan", HTTP_GET, handleScan);
  server->on("/api/city", HTTP_GET, handleCity);
  server->on("/api/done", HTTP_POST, handleDone);
  server->on("/api/update", HTTP_POST, handleUpdate);
  server->onNotFound(handleOther);
  server->begin();
  running = true;
  saved = false;
  stopAt = 0;
  idleUntil = now + IDLE_MS;
  Serial.printf("portal: on %s at %s\n", DEVICE_NAME, WiFi.softAPIP().toString().c_str());
}

void portal::stop() {
  if (!running) return;
  server->stop();
  delete server;
  server = nullptr;
  dns.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  net::hold(false);
  running = false;
  memset(pw, 0, sizeof pw);
  memset(qr, 0, sizeof qr);
  Serial.println("portal: off");
}

void portal::loop(uint32_t now) {
  if (!running) return;
  dns.processNextRequest();
  server->handleClient();
  if ((stopAt && (int32_t)(now - stopAt) >= 0) || (int32_t)(now - idleUntil) >= 0) stop();
}

bool portal::on() { return running; }
int portal::phones() { return running ? WiFi.softAPgetStationNum() : 0; }

bool portal::justSaved() {
  const bool s = saved;
  saved = false;
  return s;
}

const char *portal::ssid() { return DEVICE_NAME; }
const char *portal::pass() { return pw; }
const char *portal::qrText() { return qr; }
void portal::allowLan(bool on) { lanOK = on; }

const char *portal::apply(JsonDocument &in) { return applySave(in, false); }

void portal::buildReminders(JsonDocument &d) {
  JsonArray rem = d["rem"].to<JsonArray>();
  for (int i = 0; i < reminders::count(); i++) {
    const reminders::Reminder &r = reminders::get(i);
    JsonObject o = rem.add<JsonObject>();
    char hm[6];
    snprintf(hm, sizeof hm, "%02d:%02d", r.minute / 60, r.minute % 60);
    o["t"] = hm;
    o["days"] = r.days;
    o["date"] = r.date;
    o["text"] = utf8(r.text);
    o["ring"] = r.ring == 1;
  }
}

bool portal::cityKnown(const char *c) {
  bool known = !c[0] || !strcasecmp(c, "Las Vegas");
  for (int i = 0; i < assets::cities() && !known; i++) known = !strcasecmp(c, assets::city(i).name);
  return known;
}

void portal::debugState() {
  JsonDocument d;
  buildState(d);
  serializeJson(d, Serial);
  Serial.println();
}

void portal::debugCity(const char *q) {
  JsonDocument d;
  const char *err = cityLookup(q, d);
  if (err) Serial.printf("city: %s\n", err);
  else serializeJson(d, Serial), Serial.println();
}

void portal::debugWifi(const char *json) {
  const char *err = addWifi(json);
  Serial.printf("wifi: %s\n", err ? err : "added");
}

void portal::debugSave(const char *json) {
  JsonDocument in;
  if (deserializeJson(in, json)) {
    Serial.println("save: bad JSON");
    return;
  }
  const char *err = applySave(in);
  Serial.printf("save: %s\n", err ? err : "ok");
}
