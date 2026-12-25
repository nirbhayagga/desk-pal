// The board's Wi-Fi and update modules (net.h, ota.h), for the desktop build: the computer is
// always online, there's no Wi-Fi to set up, and the app doesn't update itself (below: it only
// says when a new version is out). The setup page is the board's own (portal.cpp, served on this
// computer: shim/WebServer.h); weather and ntfy messages are in netbg_desk.cpp.
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include "build_info.h"
#include "host.h"
#include "net.h"
#include "netbg.h"
#include "ota.h"
#include "proc.h"
#include "selfupdate.h"
#include "settings.h"

namespace net {
static bool told = false;
void begin() {}
void loop(uint32_t) {}
bool online() { return true; }
const char *current() { return "this computer"; }
bool justConnected() {
  if (told) return false;
  told = true;
  return true;
}
int count() { return 1; }
const char *ssid(int i) { return i == 0 ? "this computer" : ""; }
void forget(int) {}
void forgetAll() {}
void add(const char *, const char *) {}
void hold(bool) {}
const char *status() { return "Using this computer's internet"; }
}  // namespace net

// New versions: the app doesn't replace itself. The public build asks GitHub for the latest
// release of DESK_RELEASES ("owner/name", from CMake) a minute after it starts and then once a
// day, while "Tell me when a new version is out" (cfg.otaAuto) is on, and whenever Check for a
// new version is pressed. A newer one shows on the settings page, as a tray menu item, and in
// one notification per version. A personal build (DESK_PERSONAL) has no DESK_RELEASES and never
// asks: a public release would replace her pals and letters with the public ones. A personal
// Windows build with its own update channel (selfupdate.h) installs its updates instead.
#ifndef DESK_RELEASES
#define DESK_RELEASES ""
#endif

namespace {
constexpr uint32_t FIRST_MS = 60 * 1000UL, EVERY_MS = 24 * 3600 * 1000UL, EVERY_SELF_MS = 6 * 3600 * 1000UL;

struct Answer {
  bool ok = false;
  std::string msg, version, url;  // version and url: only for a newer release
  uint32_t installed = 0;         // selfupdate: the build it just put in place
};

std::mutex answerMu;
Answer pending;  // from the background check, picked up on the main thread
bool pendingNew = false;
std::atomic<bool> asking{false};
uint32_t nextAsk = 0, finished = 0;
char lastMsg[128] = "", newVer[24] = "", relUrl[200] = "";

void numbers(const char *s, int v[3]) {  // "v0.3.0", "0.2.0 (desktop)" -> 0 3 0, 0 2 0
  v[0] = v[1] = v[2] = 0;
  while (*s && !isdigit((unsigned char)*s)) s++;
  for (int i = 0; i < 3 && isdigit((unsigned char)*s); i++) {
    v[i] = atoi(s);
    while (isdigit((unsigned char)*s)) s++;
    if (*s != '.') break;
    s++;
  }
}

bool newer(const char *tag) {
  int a[3], b[3];
  numbers(tag, a);
  numbers(FW_VERSION, b);
  for (int i = 0; i < 3; i++)
    if (a[i] != b[i]) return a[i] > b[i];
  return false;
}

std::string mine() {  // "0.2.0" from "0.2.0 (desktop)"
  std::string v = FW_VERSION;
  return v.substr(0, v.find(' '));
}

uint32_t installedBefore = 0;  // read on the main thread before a check starts

Answer ask() {  // blocks while curl runs
  Answer a;
  if (selfup::enabled()) {
    a.ok = selfup::run(a.msg, installedBefore, a.installed) >= 0;
    return a;
  }
  HTTPClient http;
  http.setConnectTimeout(8000);
  http.setTimeout(15000);
  http.begin(String("https://api.github.com/repos/") + DESK_RELEASES + "/releases/latest");
  http.addHeader("Accept", "application/vnd.github+json");
  const int code = http.GET();
  if (code < 0) {
    a.msg = "Couldn't reach GitHub to check for a new version.";
    return a;
  }
  if (code == 404) {
    a.msg = "No releases to check against yet.";
    return a;
  }
  if (code != 200) {
    a.msg = "GitHub answered " + std::to_string(code) + "; try again later.";
    return a;
  }
  JsonDocument filter, d;
  filter["tag_name"] = true;
  filter["html_url"] = true;
  if (deserializeJson(d, http.getStream(), DeserializationOption::Filter(filter))) {
    a.msg = "Couldn't read GitHub's answer.";
    return a;
  }
  const std::string tag = d["tag_name"] | "", url = d["html_url"] | "";
  a.ok = !tag.empty();
  if (!a.ok) {
    a.msg = "Couldn't read GitHub's answer.";
  } else if (newer(tag.c_str()) && url.rfind("https://github.com/", 0) == 0) {
    a.version = tag.substr(tag.find_first_of("0123456789"));
    a.url = url;
    a.msg = "Desk Pal " + a.version + " is out (this is " + mine() + ").";
  } else {
    a.msg = "Up to date (" + mine() + ").";
  }
  return a;
}

void take(const Answer &a) {  // on the main thread
  snprintf(lastMsg, sizeof lastMsg, "%s", a.msg.c_str());
  finished++;
  Serial.printf("ota: %s\n", lastMsg);
  if (!a.ok) return;  // a failed check keeps what an earlier one found
  if (a.installed) {
    Preferences p;
    p.begin("deskota");
    p.putUInt("got", a.installed);
    p.end();
    host::popup("Desk Pal updated itself", "It's restarting now.");
    host::restart();  // saves, then starts the new app in this one's place
    return;
  }
  snprintf(newVer, sizeof newVer, "%s", a.version.c_str());
  snprintf(relUrl, sizeof relUrl, "%s", a.url.c_str());
  if (!newVer[0]) return;
  Preferences p;  // one notification per version, even across restarts
  p.begin("deskota");
  if (p.getString("told") != newVer) {
    p.putString("told", newVer);
    host::popup(("Desk Pal " + a.version + " is out").c_str(), "Get it from the tray icon's menu, or from Settings.");
  }
  p.end();
}

void start() {  // curl can take seconds: it runs on a thread, and loop() picks up the answer
  if (asking.exchange(true)) return;
  if (selfup::enabled()) {
    Preferences p;
    p.begin("deskota");
    installedBefore = p.getUInt("got", 0);
    p.end();
  }
  std::thread([] {
    Answer a = ask();
    std::lock_guard<std::mutex> l(answerMu);
    pending = a;
    pendingNew = true;
    asking = false;
  }).detach();
}
}  // namespace

namespace ota {
void begin() { nextAsk = host::nowMs() + FIRST_MS; }

bool loop(uint32_t now) {
  if (!enabled()) return false;
  {
    std::lock_guard<std::mutex> l(answerMu);
    if (pendingNew) {
      pendingNew = false;
      take(pending);
    }
  }
  if (cfg.otaAuto && !host::isHeadless() && (int32_t)(now - nextAsk) >= 0) {
    nextAsk = now + (selfup::enabled() ? EVERY_SELF_MS : EVERY_MS);
    start();
  }
  return false;  // true would mean "I got an update!"
}

bool enabled() { return (DESK_RELEASES[0] || selfup::enabled()) && proc::available(); }

// Starts a check and returns; the answer shows up in lastMessage(), and checks() goes up by one.
bool check(bool, char *msg, size_t n, void (*)(const char *, int)) {
  if (!enabled()) {
    Answer a;
    a.msg = "The desktop app doesn't update itself.";
    take(a);
  } else {
    start();
  }
  if (msg && n) snprintf(msg, n, "%s", enabled() ? "Checking for a new version..." : lastMsg);
  return true;
}

uint32_t checks() { return finished; }

const char *lastMessage() { return lastMsg; }
const char *newVersion() { return newVer; }
const char *releaseUrl() { return relUrl; }
}  // namespace ota
