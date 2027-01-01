#include "netbg.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include <Preferences.h>
#include <WiFi.h>

#include "settings.h"

namespace {

enum JobKind : uint8_t { J_WEATHER, J_HEART };
struct Job {
  JobKind kind;
  char from[40];
  char text[84];  // a note (pages: up to 80 letters); "" is a heart
};
struct WeatherAnswer {
  Weather w;
  bool ok;
};

// How often it asks the ntfy server for new messages: over HTTPS each one borrows the screen
// buffer (a short pause), so less often; at night, every half hour. After a failure it waits
// twice as long each time (up to the half hour), since a server that doesn't answer holds the
// screen still for the whole connect timeout.
constexpr uint32_t POLL_MS = 45000, POLL_TLS_MS = 180000, POLL_MAX_MS = 1800000;
QueueHandle_t jobs, weatherQ, msgQ, heartQ;
SemaphoreHandle_t lent, returned;  // the screen buffer: freed for us, and given back
volatile bool paused = false, busy = false, wantMem = false, night = false;
uint32_t lastTime = 0;  // the newest message's time, kept across restarts
char seen[8][16];       // the last few message ids, so one never shows twice
int seenAt = 0;

// The settings as they are now; the phone page can change them from the main loop meanwhile.
struct Snap {
  char server[sizeof cfg.ntfyServer], topic[sizeof cfg.ntfyTopic], reply[sizeof cfg.ntfyReply], token[sizeof cfg.ntfyToken];
  char lat[sizeof cfg.lat], lon[sizeof cfg.lon];
  bool fahrenheit, on;
};
Snap snap() {
  Snap s;
  memcpy(s.server, cfg.ntfyServer, sizeof s.server);
  memcpy(s.topic, cfg.ntfyTopic, sizeof s.topic);
  memcpy(s.reply, cfg.ntfyReply, sizeof s.reply);
  memcpy(s.token, cfg.ntfyToken, sizeof s.token);
  memcpy(s.lat, cfg.lat, sizeof s.lat);
  memcpy(s.lon, cfg.lon, sizeof s.lon);
  s.server[sizeof s.server - 1] = s.topic[sizeof s.topic - 1] = s.reply[sizeof s.reply - 1] = s.token[sizeof s.token - 1] = 0;
  s.lat[sizeof s.lat - 1] = s.lon[sizeof s.lon - 1] = 0;
  s.fahrenheit = cfg.fahrenheit;
  s.on = cfg.ntfyOn;
  return s;
}

String root(const Snap &c) {
  String u = c.server;
  while (u.endsWith("/")) u.remove(u.length() - 1);
  return u;
}

bool open(HTTPClient &http, NetworkClientSecure &tls, const String &url, const Snap &c) {
  http.setConnectTimeout(5000);
  http.setTimeout(10000);
  http.useHTTP10(true);
  bool ok;
  if (url.startsWith("https://")) {
    tls.useBuiltinCACertBundle();
    ok = http.begin(tls, url);
  } else {
    ok = http.begin(url);
  }
  if (ok && c.token[0]) http.addHeader("Authorization", String("Bearer ") + c.token);
  return ok;
}

bool seenBefore(const char *id) {
  for (auto &s : seen)
    if (!strcmp(s, id)) return true;
  snprintf(seen[seenAt++ % 8], sizeof seen[0], "%s", id);
  return false;
}

bool poll(const Snap &c) {
  static int lastCode = 200;
  HTTPClient http;
  NetworkClientSecure tls;
  // since: a second after the newest one seen, or the last 12 hours the first time.
  const String url = root(c) + "/" + c.topic + "/json?poll=1&since=" + (lastTime ? String(lastTime + 1) : String("12h"));
  if (!open(http, tls, url, c)) return false;
  const int code = http.GET();
  if (code != 200) {
    if (code != lastCode) {
      char e[96] = "";
      tls.lastError(e, sizeof e);
      Serial.printf("ntfy: HTTP %d %s (largest free block %u)\n", code, e, (unsigned)ESP.getMaxAllocHeap());
    }
    lastCode = code;
    http.end();
    return false;
  }
  lastCode = code;
  JsonDocument filter;
  for (const char *k : {"id", "time", "event", "title", "message"}) filter[k] = true;
  uint32_t newest = lastTime;
  for (;;) {  // one JSON object a line
    JsonDocument d;
    if (deserializeJson(d, http.getStream(), DeserializationOption::Filter(filter))) break;
    const uint32_t t = d["time"] | 0UL;
    const char *id = d["id"] | "";
    if (strcmp(d["event"] | "", "message") || t <= lastTime || seenBefore(id)) continue;
    netbg::Incoming in = {};
    in.time = t;
    snprintf(in.title, sizeof in.title, "%s", d["title"] | "");
    snprintf(in.text, sizeof in.text, "%s", d["message"] | "");
    Serial.printf("ntfy: message %s, %u bytes\n", id, (unsigned)strlen(in.text));
    xQueueSend(msgQ, &in, 0);  // if two are already waiting, this one is dropped
    newest = max(newest, t);
  }
  http.end();
  if (newest > lastTime) {
    lastTime = newest;
    Preferences p;
    p.begin("ntfy", false);
    p.putUInt("t", lastTime);
    p.end();
  }
  return true;
}

// A heart, or a short note when text isn't empty.
bool heart(const Snap &c, const char *from, const char *text) {
  if (!c.server[0] || !c.reply[0]) return false;
  HTTPClient http;
  NetworkClientSecure tls;
  if (!open(http, tls, root(c) + "/", c)) return false;
  JsonDocument d;  // ntfy takes a message as JSON at the server's root
  d["topic"] = c.reply;
  if (text[0]) {
    d["message"] = text;
    d["title"] = from[0] ? String(from) + " says" : String("From your desk pal");
    d["tags"][0] = "speech_balloon";
  } else {
    d["message"] = "❤️";
    d["title"] = from[0] ? String(from) + " sent you a heart" : String("A heart from your desk pal");
    d["tags"][0] = "heart";
  }
  String body;
  serializeJson(d, body);
  http.addHeader("Content-Type", "application/json");
  const int code = http.POST(body);
  http.end();
  Serial.printf("ntfy: %s sent, HTTP %d\n", text[0] ? "note" : "heart", code);
  return code == 200;
}

// For an HTTPS server: wait until the main loop has freed the screen buffer (false if it
// doesn't within a minute, say while she's touching the screen the whole time).
bool borrow(const Snap &c) {
  if (strncmp(c.server, "https://", 8)) return true;
  wantMem = true;
  const bool ok = xSemaphoreTake(lent, pdMS_TO_TICKS(60000)) == pdTRUE;
  wantMem = false;
  return ok;
}

void giveBack(const Snap &c) {
  if (!strncmp(c.server, "https://", 8)) xSemaphoreGive(returned);
}

void task(void *) {
  uint32_t nextPoll = millis() + 15000;
  int fails = 0;
  bool wasNight = false;
  for (;;) {
    Job j;
    const bool got = xQueueReceive(jobs, &j, pdMS_TO_TICKS(500)) == pdTRUE;
    const bool up = !paused && WiFi.status() == WL_CONNECTED;
    const Snap c = snap();
    busy = up;
    if (got && j.kind == J_WEATHER) {
      WeatherAnswer a = {};
      a.ok = up && weatherFetch(a.w, c.lat, c.lon, c.fahrenheit);
      xQueueOverwrite(weatherQ, &a);
    }
    if (wasNight && !night && (int32_t)(nextPoll - millis()) > 60000) nextPoll = millis() + 60000;  // good morning
    wasNight = night;
    const bool heartDue = got && j.kind == J_HEART;
    const bool pollDue = up && c.on && c.server[0] && c.topic[0] && (int32_t)(millis() - nextPoll) >= 0;
    if (heartDue || pollDue) {
      // One borrowed stretch covers both: a heart, then a look for new messages.
      const bool ok = up && borrow(c);
      if (heartDue) {
        const bool sent = ok && heart(c, j.from, j.text);
        xQueueOverwrite(heartQ, &sent);
      }
      if (ok && c.on && c.topic[0]) {
        fails = poll(c) ? 0 : min(fails + 1, 6);
        uint32_t wait = strncmp(c.server, "https://", 8) ? POLL_MS : POLL_TLS_MS;
        wait = night ? POLL_MAX_MS : min(wait << fails, POLL_MAX_MS);
        nextPoll = millis() + wait;
      }
      if (ok) giveBack(c);
    }
    busy = false;
  }
}

}  // namespace

void netbg::begin() {
  jobs = xQueueCreate(3, sizeof(Job));
  weatherQ = xQueueCreate(1, sizeof(WeatherAnswer));
  heartQ = xQueueCreate(1, sizeof(bool));
  msgQ = xQueueCreate(2, sizeof(Incoming));
  lent = xSemaphoreCreateBinary();
  returned = xSemaphoreCreateBinary();
  Preferences p;
  p.begin("ntfy", true);
  lastTime = p.getUInt("t", 0);
  p.end();
  xTaskCreatePinnedToCore(task, "net", 8192, nullptr, 1, nullptr, 0);
}

void netbg::pause(bool on) { paused = on; }
bool netbg::idle() { return !busy; }
bool netbg::wantsMemory() { return wantMem; }
void netbg::quiet(bool on) { night = on; }

void netbg::lendMemory(uint32_t maxMs) {
  xSemaphoreTake(returned, 0);  // a late one from a loan that ran out of time
  xSemaphoreGive(lent);
  if (xSemaphoreTake(returned, pdMS_TO_TICKS(maxMs)) != pdTRUE) Serial.println("netbg: the request ran long");
}

void netbg::askWeather() {
  const Job j = {J_WEATHER, "", ""};
  xQueueSend(jobs, &j, 0);
}

bool netbg::weather(Weather &out, bool &ok) {
  WeatherAnswer a;
  if (xQueueReceive(weatherQ, &a, 0) != pdTRUE) return false;
  out = a.w;
  ok = a.ok;
  return true;
}

bool netbg::message(Incoming &out) { return xQueueReceive(msgQ, &out, 0) == pdTRUE; }

void netbg::sendHeart(const char *from) { sendNote(from, ""); }

void netbg::sendNote(const char *from, const char *text) {
  Job j = {J_HEART, "", ""};
  snprintf(j.from, sizeof j.from, "%s", from);
  snprintf(j.text, sizeof j.text, "%s", text);
  xQueueSend(jobs, &j, 0);
}

bool netbg::heartSent(bool &ok) { return xQueueReceive(heartQ, &ok, 0) == pdTRUE; }

bool netbg::messagesOn() { return cfg.ntfyOn && cfg.ntfyServer[0] && cfg.ntfyTopic[0]; }
