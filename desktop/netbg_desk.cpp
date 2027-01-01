// netbg.h for the desktop build: the same ntfy messages, hearts and weather as the board, on a
// thread of its own. The computer has memory to spare, so nothing borrows the screen buffer and
// it checks for messages every half minute (every five at night). In the browser there's no
// curl: no messages, and the weather comes from the page (desk.cpp).
#include "netbg.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>
#include "host.h"
#include "settings.h"

namespace {

using Clock = std::chrono::steady_clock;
constexpr std::chrono::seconds POLL{30}, POLL_NIGHT{300}, POLL_MAX{1800};

struct Snap {
  std::string server, topic, reply, token, lat, lon;
  bool fahrenheit = false, on = false;
};

std::mutex mu;
std::condition_variable wake;
Snap settings;  // copied from cfg on the main thread
std::deque<std::pair<std::string, std::string>> hearts;  // who from, and a note ("" is a heart)
bool wantWeather = false;
std::deque<netbg::Incoming> inbox;
bool weatherReady = false, weatherOk = false;
Weather weatherGot;
std::deque<bool> heartsDone;
uint32_t lastTime = 0, savedTime = 0;
std::atomic<bool> paused{false}, busy{false}, night{false};
char seen[8][16];
int seenAt = 0;

Snap snap() {
  Snap s;
  s.server = cfg.ntfyServer;
  s.topic = cfg.ntfyTopic;
  s.reply = cfg.ntfyReply;
  s.token = cfg.ntfyToken;
  s.lat = cfg.lat;
  s.lon = cfg.lon;
  s.fahrenheit = cfg.fahrenheit;
  s.on = cfg.ntfyOn;
  while (!s.server.empty() && s.server.back() == '/') s.server.pop_back();
  return s;
}

bool seenBefore(const char *id) {
  for (auto &s : seen)
    if (!strcmp(s, id)) return true;
  snprintf(seen[seenAt++ % 8], sizeof seen[0], "%s", id);
  return false;
}

void auth(HTTPClient &http, const Snap &c) {
  if (!c.token.empty()) http.addHeader("Authorization", String("Bearer ") + c.token.c_str());
}

bool poll(const Snap &c) {
  HTTPClient http;
  http.setConnectTimeout(5000);
  http.setTimeout(10000);
  uint32_t since;
  {
    std::lock_guard<std::mutex> l(mu);
    since = lastTime;
  }
  http.begin(String((c.server + "/" + c.topic + "/json?poll=1&since=").c_str()) + (since ? String(since + 1) : String("12h")));
  auth(http, c);
  const int code = http.GET();
  if (code != 200) {
    static int lastCode = 200;
    if (code != lastCode) Serial.printf("ntfy: HTTP %d\n", code);
    lastCode = code;
    return false;
  }
  JsonDocument filter;
  for (const char *k : {"id", "time", "event", "title", "message"}) filter[k] = true;
  const std::string &all = http.getStream();
  uint32_t newest = since;
  size_t a = 0;
  while (a < all.size()) {  // one JSON object a line
    size_t b = all.find('\n', a);
    if (b == std::string::npos) b = all.size();
    JsonDocument d;
    const bool bad = (bool)deserializeJson(d, all.substr(a, b - a), DeserializationOption::Filter(filter));
    a = b + 1;
    if (bad) continue;
    const uint32_t t = d["time"] | 0UL;
    const char *id = d["id"] | "";
    if (strcmp(d["event"] | "", "message") || t <= since || seenBefore(id)) continue;
    netbg::Incoming in = {};
    in.time = t;
    snprintf(in.title, sizeof in.title, "%s", d["title"] | "");
    snprintf(in.text, sizeof in.text, "%s", d["message"] | "");
    Serial.printf("ntfy: message %s, %u bytes\n", id, (unsigned)strlen(in.text));
    std::lock_guard<std::mutex> l(mu);
    if (inbox.size() < 8) inbox.push_back(in);
    newest = std::max(newest, t);
  }
  std::lock_guard<std::mutex> l(mu);
  lastTime = std::max(lastTime, newest);
  return true;
}

bool heart(const Snap &c, const std::string &from, const std::string &text) {
  if (c.server.empty() || c.reply.empty()) return false;
  HTTPClient http;
  http.setConnectTimeout(5000);
  http.setTimeout(10000);
  http.begin((c.server + "/").c_str());
  auth(http, c);
  JsonDocument d;  // ntfy takes a message as JSON at the server's root
  d["topic"] = c.reply;
  if (!text.empty()) {
    d["message"] = text;
    d["title"] = from.empty() ? std::string("From your desk pal") : from + " says";
    d["tags"][0] = "speech_balloon";
  } else {
    d["message"] = "❤️";
    d["title"] = from.empty() ? std::string("A heart from your desk pal") : from + " sent you a heart";
    d["tags"][0] = "heart";
  }
  String body;
  serializeJson(d, body);
  http.addHeader("Content-Type", "application/json");
  const int code = http.POST(body);
  Serial.printf("ntfy: %s sent, HTTP %d\n", text.empty() ? "heart" : "note", code);
  return code == 200;
}

void task() {
  auto nextPoll = Clock::now() + std::chrono::seconds(5);
  int fails = 0;
  for (;;) {
    Snap c;
    std::string from, note;
    bool doHeart = false, doWeather = false;
    {
      std::unique_lock<std::mutex> l(mu);
      wake.wait_for(l, std::chrono::seconds(1), [] { return !paused && (!hearts.empty() || wantWeather); });
      if (paused) continue;
      c = settings;
      if (!hearts.empty()) from = hearts.front().first, note = hearts.front().second, hearts.pop_front(), doHeart = true;
      doWeather = wantWeather;
      wantWeather = false;
    }
    busy = true;
    if (doWeather) {
      Weather w;
      const bool ok = weatherFetch(w, c.lat.c_str(), c.lon.c_str(), c.fahrenheit);
      std::lock_guard<std::mutex> l(mu);
      weatherGot = w;
      weatherOk = ok;
      weatherReady = true;
    }
    if (doHeart) {
      const bool sent = heart(c, from, note);
      std::lock_guard<std::mutex> l(mu);
      heartsDone.push_back(sent);
    }
    if (c.on && !c.server.empty() && !c.topic.empty() && (doHeart || Clock::now() >= nextPoll)) {
      fails = poll(c) ? 0 : std::min(fails + 1, 6);
      const auto wait = night ? POLL_NIGHT : std::min(POLL * (1 << fails), POLL_MAX);
      nextPoll = Clock::now() + wait;
    }
    busy = false;
  }
}

}  // namespace

void netbg::begin() {
  Preferences p;
  p.begin("ntfy", true);
  lastTime = savedTime = p.getUInt("t", 0);
  p.end();
  settings = snap();
#if !defined(__EMSCRIPTEN__)
  std::thread(task).detach();
#endif
}

// Called from the main loop every pass (desk.cpp): hands the thread the latest settings, and
// saves the newest message's time (Preferences belong to the main thread).
void netbgDeskSync() {
  uint32_t t;
  {
    std::lock_guard<std::mutex> l(mu);
    settings = snap();
    t = lastTime;
  }
  if (t != savedTime) {
    savedTime = t;
    Preferences p;
    p.begin("ntfy", false);
    p.putUInt("t", t);
    p.end();
  }
}

// The browser build's weather, fetched by the page.
void netbgDeskWeather(const Weather &w, bool ok) {
  std::lock_guard<std::mutex> l(mu);
  weatherGot = w;
  weatherOk = ok;
  weatherReady = true;
}

void netbg::pause(bool on) { paused = on; }
bool netbg::idle() { return !busy; }
bool netbg::wantsMemory() { return false; }
void netbg::lendMemory(uint32_t) {}
void netbg::quiet(bool on) { night = on; }

void netbg::askWeather() {
  std::lock_guard<std::mutex> l(mu);
  wantWeather = true;
  wake.notify_one();
}

bool netbg::weather(Weather &out, bool &ok) {
  std::lock_guard<std::mutex> l(mu);
  if (!weatherReady) return false;
  weatherReady = false;
  out = weatherGot;
  ok = weatherOk;
  return true;
}

bool netbg::message(Incoming &out) {
  std::lock_guard<std::mutex> l(mu);
  if (inbox.empty()) return false;
  out = inbox.front();
  inbox.pop_front();
  host::notify(out.title[0] ? out.title : "A message came", out.text);
  return true;
}

void netbg::sendHeart(const char *from) { sendNote(from, ""); }

void netbg::sendNote(const char *from, const char *text) {
  std::lock_guard<std::mutex> l(mu);
  hearts.emplace_back(from ? from : "", text ? text : "");
  wake.notify_one();
}

bool netbg::heartSent(bool &ok) {
  std::lock_guard<std::mutex> l(mu);
  if (heartsDone.empty()) return false;
  ok = heartsDone.front();
  heartsDone.pop_front();
  host::heartSent(ok);
  return true;
}

bool netbg::messagesOn() { return cfg.ntfyOn && cfg.ntfyServer[0] && cfg.ntfyTopic[0]; }
