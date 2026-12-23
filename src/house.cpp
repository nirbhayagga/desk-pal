#include "house.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <esp_random.h>
#include <stddef.h>
#include <string.h>
#include <utility>
#include "app.h"
#include "houseudp.h"
#include "letters.h"
#include "messages.h"
#include "net.h"
#include "pack.h"
#include "pages.h"
#include "pet.h"
#include "portal.h"
#include "reminders.h"
#include "seal.h"
#include "settings.h"
#include "skins.h"
#include "text.h"

uint32_t house::palVer = 0, house::palOwner = 0;

namespace {

using namespace house;

constexpr uint8_t PROTO = 2;  // 2: three can live together (pet.h)
constexpr uint16_t PORT = 47325;
constexpr size_t MAX_BODY = 1300;       // fits one Wi-Fi packet with the lock around it
constexpr uint32_t LOST_MS = 45000;     // longer than the board ever stops for a download

// S_PETS: names and outfits, in eight parts by pet id, so each fits a packet.
// New ones go last, so a board that hasn't been updated yet still knows the rest.
enum Section : uint8_t { S_HOUSE, S_ME, S_PLACE, S_HABITS, S_SETS, S_REM, S_LETTERS, S_PETS, S_PAIRS = S_PETS + 8, S_COUNT };
enum Type : uint8_t { T_HELLO = 1, T_WANT, T_SECTION, T_EVENT, T_ACK, T_BYE };
enum : uint8_t { F_SETTLED = 1, F_TAKING = 2, F_DARK = 4, F_PAL = 8, F_FIXED = 16, F_COMPUTER = 32 };

struct __attribute__((packed)) Head {
  uint32_t id, session, to, seq;  // to: the other's session, or 0
  uint8_t type;
};
struct __attribute__((packed)) Digest {
  uint32_t ver, hash;
};
struct __attribute__((packed)) Hello {
  uint8_t proto, flags, room, spot, sections;
  uint32_t joined, skin, palVer, palOwner;
  Digest d[S_COUNT];  // last, so a newer build can have more
};
struct __attribute__((packed)) SectionHead {
  uint8_t s;
  Digest d;
};
static_assert(sizeof(Hello) < MAX_BODY, "fits a packet");

struct Peer {
  uint32_t id = 0, session = 0, ip = 0, seq = 0, seenAt = 0, linkedAt = 0;
  bool linked = false;
  int skin = -1;  // the pal that's out there
  Hello hello = {};
} peers[MAX_OTHERS];

struct Out {  // an event on its way
  bool on = false;
  uint8_t ev = 0, n = 0, data[60];
  uint32_t to = 0, id = 0, nextAt = 0, until = 0;
} outs[10];

uint32_t myId = 0, session = 0, seq = 0;
uint32_t taking = 0;    // bits: the sections it takes from whoever was here first
bool settled = false;   // it has met the others of this house
uint32_t codeHash = 0, joined = 0;  // the code it has, and since when
char code[sizeof cfg.houseCode] = "";
seal::Key key;
bool running = false, tracking = false, helloSoon = false;
uint8_t *rx = nullptr, *tx = nullptr;
uint32_t openedAt = 0, helloAt = 0, findAt = 0, checkAt = 0, strangerAt = 0, fullAt = 0, oldAt = 0, eventId = 0;
int checkNext = 0;
uint32_t remHoldUntil = 0;
Digest mine[S_COUNT], skip[S_COUNT];  // skip: pulled already, and it still doesn't match (another pack, a newer build)
uint32_t seenEv[16];
uint8_t seenAns[16];
int seenAt = 0;
Here now_ = {};

// ---- saved ----

void saveState() {
  Preferences p;
  p.begin("house", false);
  p.putULong("id", myId);
  p.putULong("code", codeHash);
  p.putULong("joined", joined);
  p.putBool("settled", settled);
  if (tracking) p.putBytes("v", mine, sizeof mine);
  p.end();
}

void newId() {
  esp_fill_random(&myId, sizeof myId);
  if (!myId) myId = 1;
}

// ---- what's in a section ----

String utf8(const char *screen) {
  char b[160];
  toUtf8(screen, b, sizeof b);
  return String(b);
}

bool petChanged(int s) {
  const Outfit o = petOutfit(s), d;
  return petCustomName(s)[0] || petCallsHer(s)[0] || o.hat != d.hat || o.scarf != d.scarf || o.shades != d.shades || o.tag != d.tag;
}

void build(int s, JsonDocument &d) {
  switch (s) {
    case S_HOUSE:
      d["housePals"] = cfg.housePals;
      d["houseSet"] = cfg.houseSet;
      d["houseLet"] = cfg.houseLet;
      d["houseAlarm"] = cfg.houseAlarm;
      d["houseOff"] = cfg.houseOff;
      break;
    case S_ME:
      d["name"] = utf8(cfg.owner);
      d["nicks"] = utf8(cfg.nicks);
      d["since"] = cfg.since;
      d["bday"] = cfg.birthday;
      d["cd"] = cfg.countdown;
      d["cdName"] = utf8(cfg.countdownName);
      break;
    case S_PLACE:
      d["place"] = utf8(cfg.place);
      d["lat"] = cfg.lat;
      d["lon"] = cfg.lon;
      d["tz"] = cfg.tz;
      d["tzName"] = cfg.tzName;
      d["city"] = cfg.city;
      d["fahr"] = cfg.fahrenheit;
      d["h24"] = cfg.h24;
      d["hol"] = cfg.holidays;
      break;
    case S_HABITS:
      d["bed"] = cfg.bed;
      d["wake"] = cfg.wake;
      d["night"] = cfg.night;
      d["friends"] = cfg.friends;
      d["talk"] = cfg.talk;
      d["es"] = cfg.es;
      d["hi"] = cfg.hi;
      d["crave"] = cfg.cravings;
      break;
    case S_SETS: {
      JsonArray h = d["home"].to<JsonArray>(), v = d["visit"].to<JsonArray>();
      for (int i = 0; i < skinCount() && i < 64; i++) {
        if (petLivesHere(i)) h.add(skinId(i));
        if (petVisits(i)) v.add(skinId(i));
      }
      break;
    }
    case S_REM: portal::buildReminders(d); break;
    case S_LETTERS: {
      JsonArray o = d["o"].to<JsonArray>();
      for (int k = 0; k < letters::openedCount(); k++) o.add(letters::openedId(k));
      d["card"] = pageCardDay();
      d["tour"] = pageTourDone();
      JsonArray m = d["m"].to<JsonArray>();  // messages read, by when they were sent
      for (int k = 0; k < messages::count(); k++)
        if (messages::head(k).opened) m.add(messages::head(k).time);
      break;
    }
    case S_PAIRS: {
      JsonArray a = d["w"].to<JsonArray>();
      for (int i = 0; i < skinCount() && i < 64; i++) {  // twos, in the same order everywhere: by id
        int m[2];
        for (int k = 0, n = petMates(i, m); k < n; k++)
          if (m[k] > i) {
            const uint32_t x = skinId(i), y = skinId(m[k]);
            a.add(min(x, y));
            a.add(max(x, y));
          }
      }
      break;
    }
    default: {
      JsonArray a = d["p"].to<JsonArray>();
      for (int i = 0; i < skinCount() && i < 64; i++) {
        if ((int)(skinId(i) % 8) != s - S_PETS || !petChanged(i)) continue;
        const Outfit o = petOutfit(i);
        JsonObject p = a.add<JsonObject>();
        p["i"] = skinId(i);
        p["n"] = utf8(petCustomName(i));
        p["c"] = utf8(petCallsHer(i));
        JsonArray w = p["o"].to<JsonArray>();
        for (int v : {o.hat, o.scarf, o.shades, o.tag}) w.add(v);
      }
    }
  }
}

struct Hasher {  // what serializeJson writes to: FNV-1a
  uint32_t h = 2166136261u;
  size_t write(uint8_t c) {
    h = (h ^ c) * 16777619u;
    return 1;
  }
  size_t write(const uint8_t *p, size_t n) {
    for (size_t i = 0; i < n; i++) write(p[i]);
    return n;
  }
};

uint32_t hashOf(int s) {
  if (s == S_LETTERS) {  // the same whatever order they were read in
    uint32_t h = 17 + pageTourDone() * 7919u + (uint32_t)pageCardDay() * 2654435761u;
    for (int k = 0; k < letters::openedCount(); k++) {
      uint32_t v = letters::openedId(k) * 2654435761u;
      h += v ^ v >> 15;
    }
    for (int k = 0; k < messages::count(); k++)
      if (messages::head(k).opened) h += (messages::head(k).time ^ 0x5bd1e995) * 16777619u;
    return h;
  }
  JsonDocument d;
  build(s, d);
  Hasher w;
  serializeJson(d, w);
  return w.h;
}

bool shared(int s) {
  switch (s) {
    case S_HOUSE: return true;
    case S_REM: return cfg.houseAlarm;
    case S_LETTERS: return cfg.houseLet;
    default: return cfg.houseSet;
  }
}

// Anything but the build's defaults in there (only those are saved: settings.cpp).
bool customized(int s) {
  static const char *const KEYS[][10] = {
      {"hPals", "hSet", "hLet", "hAlarm", "hOff"},
      {"owner", "nicks", "since", "bday", "cd", "cdName"},
      {"lat", "lon", "place", "tz", "tzName", "city", "fahr", "h24", "hol"},
      {"bed", "wake", "night", "friends", "talk", "es", "hi", "crave"},
  };
  if (s == S_REM) return reminders::count() > 0;
  if (s == S_PAIRS) {
    for (int i = 0; i < skinCount() && i < 64; i++)
      if (petMate(i) >= 0) return true;
    return false;
  }
  if (s >= S_PETS) {
    for (int i = 0; i < skinCount() && i < 64; i++)
      if ((int)(skinId(i) % 8) == s - S_PETS && petChanged(i)) return true;
    return false;
  }
  if (s == S_LETTERS) return false;
  Preferences p;
  bool yes = false;
  p.begin(s == S_SETS ? "pet" : "cfg", true);
  if (s == S_SETS) yes = p.isKey("home") || p.isKey("visit");
  else
    for (const char *k : KEYS[s]) yes |= k && p.isKey(k);
  p.end();
  return yes;
}

uint32_t nextVer(uint32_t v) {
  const uint32_t t = clockKnown() ? (uint32_t)time(nullptr) : 0;
  return max(t, v + 1);
}

void startTracking() {
  if (tracking) return;
  tracking = true;
  Preferences p;
  p.begin("house", true);
  const size_t n = p.getBytesLength("v");  // an older build saved fewer sections
  const size_t had = n <= sizeof mine && n % sizeof(Digest) == 0 && p.getBytes("v", mine, n) == n ? n / sizeof(Digest) : 0;
  p.end();
  if (had == S_COUNT) return;  // changes since then (made while it was off the house) show up as edits
  for (int s = had; s < S_COUNT; s++) mine[s] = {customized(s) ? 1u : 0u, hashOf(s)};
  saveState();
}

// ---- taking a section from another one ----

int skinOf(uint32_t id) {
  for (int i = 0; i < skinCount() && i < 64; i++)
    if (skinId(i) == id) return i;
  return -1;
}

void apply(int s, JsonDocument &d, uint32_t ver, uint32_t now) {
  switch (s) {
    case S_PLACE:
      if (!portal::cityKnown(d["city"] | "")) d.remove("city");
      portal::apply(d);
      break;
    case S_HOUSE: case S_ME: case S_HABITS: case S_REM: portal::apply(d); break;
    case S_SETS: {
      uint64_t h = 0, v = 0;
      for (JsonVariant x : d["home"].as<JsonArray>())
        if (const int i = skinOf(x.as<uint32_t>()); i >= 0) h |= 1ULL << i;
      for (JsonVariant x : d["visit"].as<JsonArray>())
        if (const int i = skinOf(x.as<uint32_t>()); i >= 0) v |= 1ULL << i;
      if (h != petHomeSet() || v != petVisitSet()) petSetSets(h, v);
      break;
    }
    case S_PAIRS: {
      int8_t with[64];
      memset(with, -1, sizeof with);
      JsonArray a = d["w"];
      for (size_t k = 0; k + 1 < a.size(); k += 2) {
        const int x = skinOf(a[k].as<uint32_t>()), y = skinOf(a[k + 1].as<uint32_t>());
        petLink(with, x, y);
      }
      petSetMates(with);
      break;
    }
    case S_LETTERS:
      if (ver > mine[s].ver) {  // reset over there since: its list is the list
        letters::resetOpened();
        pageTourReset();
      }
      for (JsonVariant x : d["o"].as<JsonArray>()) letters::addOpened(x.as<uint16_t>());
      letters::saveOpened();
      if (d["tour"] | false) pageTourSeen();
      pageCardSeen(d["card"] | 0L, now);
      for (JsonVariant x : d["m"].as<JsonArray>())
        for (int k = 0; k < messages::count(); k++)
          if (messages::head(k).time == x.as<uint32_t>()) messages::markOpened(k);
      break;
    default:
      for (int i = 0; i < skinCount() && i < 64; i++) {
        if ((int)(skinId(i) % 8) != s - S_PETS) continue;
        char name[24] = "", calls[24] = "";
        Outfit o;
        for (JsonObject p : d["p"].as<JsonArray>()) {
          if ((p["i"] | 0u) != skinId(i)) continue;
          toScreen(p["n"] | "", name, sizeof name);
          toScreen(p["c"] | "", calls, sizeof calls);
          o.hat = (p["o"][0] | 0) % petHatPicks();
          o.scarf = (p["o"][1] | 0) % PK_COUNT;
          o.shades = (p["o"][2] | 0) % PK_COUNT;
          o.tag = (p["o"][3] | 0) % TAG_COUNT;
        }
        if (strcmp(name, petCustomName(i))) petSetName(i, name, now);
        petSetCallsHer(i, calls);
        const Outfit was = petOutfit(i);
        if (memcmp(&was, &o, sizeof o)) petSetOutfit(i, o, now);
      }
  }
  topDirty = true;
}

// ---- sending ----

void sendTo(uint32_t ip, uint32_t toSession, Type type, const void *body, size_t n) {
  if (!tx || n > MAX_BODY) return;
  const Head h = {myId, session, toSession, ++seq, type};
  memcpy(tx + seal::FRONT, &h, sizeof h);
  if (n && body != tx + seal::FRONT + sizeof h) memcpy(tx + seal::FRONT + sizeof h, body, n);
  houseudp::send(ip, tx, seal::lock(key, tx, sizeof h + n));
}

void sendPeer(const Peer &p, Type type, const void *body, size_t n) { sendTo(p.ip, p.session, type, body, n); }

void sayHello(uint32_t ip, uint32_t toSession) {
  Hello h = {};
  h.proto = PROTO;
  h.flags = (settled ? F_SETTLED : 0) | (now_.dark ? F_DARK : 0) | (petAway() && !palIsOut() ? 0 : F_PAL) | (now_.fixed ? F_FIXED : 0);
  for (int s = 0; s < S_COUNT; s++)
    if ((taking >> s & 1) && shared(s)) h.flags |= F_TAKING;
#ifdef DESKTOP
  h.flags |= F_COMPUTER;
#endif
  h.spot = cfg.houseSpot;
  h.room = now_.room;
  h.sections = S_COUNT;
  h.joined = joined;
  h.skin = skinId(petSkin());
  h.palVer = palVer;
  h.palOwner = palOwner;
  memcpy(h.d, mine, sizeof mine);
  sendTo(ip, toSession, T_HELLO, &h, sizeof h);
}

void sendSection(const Peer &p, int s) {
  uint8_t *body = tx + seal::FRONT + sizeof(Head);  // built where it goes out from
  JsonDocument d;
  build(s, d);
  SectionHead h = {(uint8_t)s, {mine[s].ver, hashOf(s)}};
  const size_t n = measureJson(d);
  if (sizeof h + n + 1 > MAX_BODY) {
    Serial.printf("house: section %d is too big to send (%u)\n", s, (unsigned)n);
    return;
  }
  memcpy(body, &h, sizeof h);
  serializeJson(d, (char *)body + sizeof h, MAX_BODY - sizeof h);
  sendPeer(p, T_SECTION, body, sizeof h + n);
}

// ---- comparing notes ----

// New in a house: whoever was there first keeps its settings (of two new ones, the one that had the
// code first, so where it was made), and the one that joins takes them. From then on the newest wins.
void meet(const Peer &p) {
  if (settled || !joined || !p.hello.joined) return;
  const bool there = (p.hello.flags & F_SETTLED) && !(p.hello.flags & F_TAKING);
  const bool win = !there && (joined != p.hello.joined ? joined < p.hello.joined : myId < p.id);
  settled = true;
  taking = 0;
  if (!win)
    for (int s = 0; s < S_COUNT; s++)
      if (s != S_LETTERS) {
        mine[s].ver = 0;
        taking |= 1u << s;
      }
  Serial.printf("house: first time here, %s\n", win ? "the others take my settings" : "taking theirs");
  saveState();
  helloSoon = true;
}

bool wanted(int s, const Digest &d, const Peer &p) {
  if (s == S_LETTERS) return d.ver > mine[s].ver || (d.ver == mine[s].ver && d.hash != mine[s].hash);
  if (p.hello.flags & F_TAKING) return false;  // it's finding out itself
  if (taking >> s & 1) return true;
  return d.ver > mine[s].ver || (d.ver == mine[s].ver && d.hash != mine[s].hash && p.id < myId);
}

void pull(const Peer &p) {
  if (!settled || !(p.hello.flags & F_SETTLED)) return;
  uint32_t mask = 0;
  for (int s = 0; s < S_COUNT && s < p.hello.sections; s++) {
    const Digest &d = p.hello.d[s];
    if (!shared(s)) continue;
    if (d.hash == mine[s].hash) {  // the same already
      if (d.ver > mine[s].ver) mine[s].ver = d.ver;
      if (!(p.hello.flags & F_TAKING)) taking &= ~(1u << s);
      continue;
    }
    if (skip[s].ver == d.ver && skip[s].hash == d.hash) continue;
    if (wanted(s, d, p)) mask |= 1u << s;
  }
  if (!(p.hello.flags & F_TAKING))  // an older build's board has nothing to say about the rest
    for (int s = p.hello.sections; s < S_COUNT; s++) taking &= ~(1u << s);
  if (mask) sendPeer(p, T_WANT, &mask, sizeof mask);
}

void takeSection(const Peer &p, const uint8_t *body, size_t n, uint32_t now) {
  SectionHead h;
  if (n <= sizeof h) return;
  memcpy(&h, body, sizeof h);
  const int s = h.s;
  if (s >= S_COUNT || !shared(s) || !settled || h.d.hash == mine[s].hash || !wanted(s, h.d, p)) return;
  JsonDocument d;
  if (deserializeJson(d, (const char *)body + sizeof h, n - sizeof h)) return;
  apply(s, d, h.d.ver, now);
  mine[s] = {max(h.d.ver, s == S_LETTERS ? mine[s].ver : 0), hashOf(s)};
  if (mine[s].hash != h.d.hash) skip[s] = h.d;
  taking &= ~(1u << s);
  saveState();
  Serial.printf("house: took section %d\n", s);
  helloSoon = true;
}

// Edits are found by looking: one section at a time, all of them every couple of seconds.
void lookForEdits(uint32_t now) {
  if ((int32_t)(now - checkAt) < 0) return;
  checkAt = now + 120;
  const int s = checkNext++ % S_COUNT;
  if (s == S_REM && remHoldUntil) {
    if ((int32_t)(now - remHoldUntil) < 0) return;
    remHoldUntil = 0;
  }
  const uint32_t h = hashOf(s);
  if (h == mine[s].hash) return;
  mine[s].hash = h;
  const bool joining = (taking >> s & 1) && shared(s) && house::linked();  // still taking theirs: what's saved here doesn't win
  if (s != S_LETTERS && !joining) {
    uint32_t v = mine[s].ver;
    for (const Peer &p : peers)
      if (p.linked) v = max(v, (uint32_t)p.hello.d[s].ver);
    mine[s].ver = nextVer(v);
  }
  if (!joining) taking &= ~(1u << s);
  saveState();
  helloSoon = true;
}

// ---- events ----

const Peer *find(uint32_t id) {
  for (const Peer &p : peers)
    if (p.linked && p.id == id) return &p;
  return nullptr;
}

uint8_t eventHere(Event e, uint32_t from, const uint8_t *d, size_t n, uint32_t now) {
  switch (e) {
    case EV_ALARM:
      if (n >= 3 && cfg.houseAlarm) appHouseAlarm(d[0], d[1] | d[2] << 8, now);
      return AN_YES;
    case EV_SEEN:
      if (cfg.houseAlarm) appHouseSeen();
      return AN_YES;
    case EV_SCREEN:
      if (n && cfg.houseOff) appHouseScreen(d[0], now);
      return AN_YES;
    default: return palEvent(e, from, d, n, now);
  }
}

void takeEvent(const Peer &p, const uint8_t *body, size_t n, uint32_t now) {
  if (n < 5) return;
  uint8_t ack[5];
  uint32_t id;
  memcpy(&id, body, 4);
  memcpy(ack, body, 4);
  int at = -1;
  for (int i = 0; i < 16; i++)
    if (seenEv[i] == id) at = i;
  if (at < 0) {  // new: not the same one sent again
    at = seenAt++ % 16;
    seenEv[at] = id;
    seenAns[at] = eventHere((Event)body[4], p.id, body + 5, n - 5, now);
  }
  ack[4] = seenAns[at];
  sendPeer(p, T_ACK, ack, sizeof ack);
}

void eventOver(Out &o, uint8_t answer, uint32_t now) {
  o.on = false;
  palAnswer((Event)o.ev, o.to, answer, now);
}

void sendEvents(uint32_t now) {
  for (Out &o : outs) {
    if (!o.on || (int32_t)(now - o.nextAt) < 0) continue;
    const Peer *p = find(o.to);
    if (!p || (int32_t)(now - o.until) >= 0) {
      eventOver(o, AN_NONE, now);
      continue;
    }
    o.nextAt = now + 400;
    uint8_t b[5 + sizeof o.data];
    memcpy(b, &o.id, 4);
    b[4] = o.ev;
    memcpy(b + 5, o.data, o.n);
    sendPeer(*p, T_EVENT, b, 5 + o.n);
  }
}

// ---- packets ----

void partWith(Peer &p, const char *why) {
  if (!p.linked) return;
  p.linked = false;
  Serial.printf("house: %08lx is gone (%s)\n", (unsigned long)p.id, why);
  topDirty = true;
}

void takeHello(Peer &p, const uint8_t *body, size_t n, uint32_t now) {
  if (n < offsetof(Hello, d)) return;
  Hello h = {};
  memcpy(&h, body, min(n, sizeof h));
  h.sections = min<size_t>(h.sections, (min(n, sizeof h) - offsetof(Hello, d)) / sizeof(Digest));
  if (h.proto != PROTO) {
    oldAt = now | 1;
    return partWith(p, "another version");
  }
  if (!p.linked || p.hello.skin != h.skin) p.skin = skinOf(h.skin);
  p.hello = h;
  if (!p.linked) {
    p.linked = true;
    p.linkedAt = now;
    helloSoon = true;
    memset(skip, 0, sizeof skip);
    topDirty = true;
    Serial.printf("house: linked with %08lx\n", (unsigned long)p.id);
  }
  meet(p);
  if (h.palVer > palVer || (h.palVer == palVer && h.palOwner < palOwner)) {
    palVer = h.palVer;
    palOwner = h.palOwner;
  }
  pull(p);
}

void take(int len, uint32_t from, uint32_t now) {
  size_t n;
  if (!seal::open(key, rx, len, n)) {
    if (seal::looksRight(rx, len)) strangerAt = now | 1;
    return;
  }
  Head h;
  if (n < sizeof h) return;
  memcpy(&h, rx + seal::FRONT, sizeof h);
  const uint8_t *body = rx + seal::FRONT + sizeof h;
  n -= sizeof h;
  if (h.id == myId) {  // my own packet back, or (never yet) two with one number
    if (h.session != session) newId(), saveState();
    return;
  }
  Peer *p = nullptr, *room = nullptr;
  for (Peer &q : peers) {
    if (q.id == h.id) p = &q;
    if (!q.linked && (!room || !q.id)) room = &q;
  }
  if (h.to != session) {  // it hasn't heard from me since one of us started: it answers this with my session in it
    if (h.type == T_HELLO && (h.to || !p || !p->linked || p->session != h.session)) sayHello(from, h.session);
    return;
  }
  if (!p || h.session != p->session) {
    if (h.type != T_HELLO) return;
    if (!p) p = room;
    if (!p) {  // the house is full
      fullAt = now | 1;
      return;
    }
    *p = Peer();
    p->id = h.id;
    p->session = h.session;
  }
  if (p->seq && (int32_t)(h.seq - p->seq) <= 0) return;  // had it
  p->seq = h.seq;
  p->ip = from;
  p->seenAt = now;
  if (h.type == T_HELLO) return takeHello(*p, body, n, now);
  if (!p->linked) return;
  switch (h.type) {
    case T_WANT: {
      uint32_t mask;
      if (n < sizeof mask) return;
      memcpy(&mask, body, sizeof mask);
      for (int s = 0, sent = 0; s < S_COUNT && sent < 4; s++)  // a few at a time; it asks again
        if ((mask >> s & 1) && shared(s)) sendSection(*p, s), sent++;
      break;
    }
    case T_SECTION: takeSection(*p, body, n, now); break;
    case T_EVENT: takeEvent(*p, body, n, now); break;
    case T_ACK:
      for (Out &o : outs)
        if (n >= 5 && o.on && o.to == p->id && !memcmp(&o.id, body, 4)) eventOver(o, body[4], now);
      break;
    case T_BYE: partWith(*p, "it left"); break;
  }
}

// ---- on and off ----

void stop() {
  if (!running) return;
  for (Peer &p : peers) {
    if (p.linked) sendPeer(p, T_BYE, nullptr, 0);
    partWith(p, "off");
    p = Peer();
  }
  houseudp::close();
  free(rx);
  free(tx);
  rx = tx = nullptr;
  running = false;
  for (Out &o : outs)
    if (o.on) eventOver(o, AN_NONE, millis());
}

void start(uint32_t now) {
  seal::keyFrom(code, key);
  constexpr size_t SIZE = seal::FRONT + sizeof(Head) + MAX_BODY + seal::BACK;
  rx = (uint8_t *)malloc(SIZE);
  tx = (uint8_t *)malloc(SIZE);
  if (!rx || !tx || !houseudp::open(PORT)) {
    free(rx);
    free(tx);
    rx = tx = nullptr;
    Serial.println("house: couldn't open the network port");
    return;
  }
  esp_fill_random(&session, sizeof session);
  if (!session) session = 1;
  esp_fill_random(&eventId, sizeof eventId);
  seq = 0;
  running = true;
  openedAt = helloAt = findAt = now;
  strangerAt = fullAt = oldAt = 0;
  palVer = 0;
  palOwner = myId;
  startTracking();
  Serial.printf("house: looking for the others (I'm %08lx)\n", (unsigned long)myId);
}

}  // namespace

void house::begin() {
  Preferences p;
  p.begin("house", true);
  myId = p.getULong("id", 0);
  codeHash = p.getULong("code", 0);
  joined = p.getULong("joined", 0);
  settled = p.getBool("settled", false);
  p.end();
  if (!myId) newId(), saveState();
  palOwner = myId;
}

void house::loop(const Here &here, uint32_t now) {
  now_ = here;
  Hasher c;
  c.write((const uint8_t *)cfg.houseCode, strlen(cfg.houseCode));
  if (c.h != codeHash) {  // a new house
    codeHash = c.h;
    joined = taking = 0;
    settled = false;
    saveState();
  }
  if (!joined && on() && clockKnown()) {
    joined = (uint32_t)time(nullptr);
    saveState();
  }
  const bool want = cfg.houseCode[0] && net::online();
  static uint32_t tryAt = 0;
  if (running && (!cfg.houseCode[0] || strcmp(code, cfg.houseCode))) stop();
  if (want && !running && (int32_t)(now - tryAt) >= 0) {
    tryAt = now + 10000;
    snprintf(code, sizeof code, "%s", cfg.houseCode);
    start(now);
  }
  if (running) {
    uint32_t from;
    const size_t max = seal::FRONT + sizeof(Head) + MAX_BODY + seal::BACK;
    for (int i = 0, n; i < 12 && (n = houseudp::receive(rx, max, from)) >= 0; i++) take(n, from, now);
    for (Peer &p : peers)
      if (p.linked && now - p.seenAt > LOST_MS) partWith(p, "no answer");
    lookForEdits(now);
    static uint8_t room = 255;
    static bool dark = false, fixed = false;
    if (room != here.room || dark != here.dark || fixed != here.fixed) {
      room = here.room;
      dark = here.dark;
      fixed = here.fixed;
      helloSoon = true;
    }
    if (helloSoon || (int32_t)(now - helloAt) >= 0) {
      helloSoon = false;
      for (const Peer &p : peers)
        if (p.linked) sayHello(p.ip, p.session);
      helloAt = now + 3000 + random(300);
    }
    if ((int32_t)(now - findAt) >= 0) {  // anybody else?
      sayHello(0, 0);
      findAt = now + (linked() || now - openedAt > 120000 ? 8000 : 2000) + random(300);
    }
    sendEvents(now);
  }
  palStep(here, now);
}

bool house::on() { return cfg.houseCode[0]; }
bool house::linked() {
  for (const Peer &p : peers)
    if (p.linked) return running;
  return false;
}
uint32_t house::me() { return myId; }

uint32_t house::rooms() {
  uint32_t m = 0;
  for (const Peer &p : peers)
    if (p.linked && cfg.housePals != PALS_APART) m |= 1u << p.hello.room;
  return m;
}

uint32_t house::roomsTaken() {
  uint32_t m = 0;
  for (const Peer &p : peers)
    if (p.linked && cfg.housePals != PALS_APART && ((p.hello.flags & F_FIXED) || p.id < myId)) m |= 1u << p.hello.room;
  return m;
}

int house::rank(int &of) {
  int r = 0;
  of = 1;
  for (const Peer &p : peers)
    if (p.linked) of++, r += p.id < myId;
  return r;
}

// Left to right: those with a place of their own first, then the rest, in the order they joined,
// in what's free. me() is in there too. Returns how many.
static int places(uint32_t ids[MAX_OTHERS + 1]) {
  struct One {
    uint32_t id, joined;
    int spot;
  } all[MAX_OTHERS + 1] = {{myId, joined, cfg.houseSpot}};
  int n = 1;
  for (const Peer &p : peers)
    if (p.linked) all[n++] = {p.id, p.hello.joined, p.hello.spot};
  auto before = [](const One &a, const One &b) {
    if (!a.spot != !b.spot) return a.spot != 0;
    return a.joined != b.joined ? a.joined < b.joined : a.id < b.id;
  };
  for (int i = 1; i < n; i++)
    for (int k = i; k > 0 && before(all[k], all[k - 1]); k--) std::swap(all[k], all[k - 1]);
  uint32_t slot[MAX_OTHERS + 1] = {};
  for (int i = 0; i < n; i++) {
    int s = constrain(all[i].spot - 1, 0, MAX_OTHERS);
    while (slot[s]) s = (s + 1) % (MAX_OTHERS + 1);
    slot[s] = all[i].id;
  }
  int k = 0;
  for (uint32_t id : slot)
    if (id) ids[k++] = id;
  return k;
}

static void fillMember(const Peer &p, Member &m) {
  m.id = p.id;
  m.skin = p.hello.flags & F_PAL ? p.skin : -1;
  m.room = p.hello.room;
  m.dark = p.hello.flags & F_DARK;
  m.computer = p.hello.flags & F_COMPUTER;
}

bool house::member(uint32_t id, Member &m) {
  const Peer *p = running ? find(id) : nullptr;
  if (p) fillMember(*p, m);
  return p;
}

int house::members(Member *out) {
  uint32_t ids[MAX_OTHERS + 1];
  int k = 0;
  for (int i = 0, n = places(ids); i < n; i++)
    if (ids[i] != myId && member(ids[i], out[k])) k++;
  return k;
}

int house::sideOf(uint32_t id) {
  uint32_t ids[MAX_OTHERS + 1];
  for (int i = 0, n = places(ids); i < n; i++) {
    if (ids[i] == id) return -1;
    if (ids[i] == myId) return 1;
  }
  return 1;
}

uint32_t house::neighbor(int side) {
  uint32_t ids[MAX_OTHERS + 1];
  const int n = places(ids);
  for (int i = 0; i < n; i++)
    if (ids[i] == myId) return i + side >= 0 && i + side < n ? ids[i + side] : 0;
  return 0;
}

void house::leave() { stop(); }

bool house::holdLetters(uint32_t now) {
  if (!running || !cfg.houseLet) return false;
  if (!linked()) return now - openedAt < 15000;
  for (const Peer &p : peers)
    if (p.linked && now - p.linkedAt < 8000 && p.hello.d[S_LETTERS].hash != mine[S_LETTERS].hash) return true;
  return false;
}

const char *house::status() {
  static const char *const ROOMS[] = {"outside", "the living room", "the bedroom", "the dining room", "the game room", "the kitchen"};
  static char s[160];
  const uint32_t now = millis();
  auto lately = [&](uint32_t at) { return at && now - at < 30000; };
  if (!on()) return "";
  if (!net::online()) return "Waiting for the Wi-Fi.";
  if (linked()) {
    Member m[MAX_OTHERS];
    const int n = members(m);
    int k = snprintf(s, sizeof s, n > 1 ? "Linked! The others show " : "Linked! The other one shows ");
    for (int i = 0; i < n; i++)
      k += snprintf(s + k, sizeof s - k, "%s%s%s", i ? i == n - 1 ? " and " : ", " : "", m[i].room < 6 ? ROOMS[m[i].room] : "a room", m[i].computer ? " (the computer)" : "");
    snprintf(s + k, sizeof s - k, lately(fullAt) ? ". There's one more, but a house is four." : ".");
    return s;
  }
  if (lately(oldAt)) return "Found another one, but one of the two needs an update.";
  if (lately(strangerAt)) return "There's another Desk Pal on this Wi-Fi, but its code is different.";
  return "Looking for the others. Give them the same code, on the same Wi-Fi.";
}

bool house::codeOK(const char *typed, char *out, size_t n) {
  size_t k = 0;
  for (const char *c = typed; *c; c++) {
    if (*c == ' ' || *c == '-') continue;
    if (!isalnum((unsigned char)*c) || k + 1 >= n) return false;
    out[k++] = tolower((unsigned char)*c);
  }
  out[k] = 0;
  return k == 0 || k >= 8;
}

void house::tell(Event e, const void *data, size_t n, uint32_t to) {
  if (!running || n > sizeof outs[0].data) return;
  for (const Peer &p : peers) {
    if (!p.linked || (to && p.id != to)) continue;
    Out *o = nullptr;
    for (Out &q : outs)
      if (!q.on) o = &q;
    if (!o) {
      palAnswer(e, p.id, AN_NONE, millis());
      continue;
    }
    o->on = true;
    o->to = p.id;
    o->ev = e;
    o->n = n;
    if (n) memcpy(o->data, data, n);
    o->id = ++eventId;
    o->nextAt = millis();
    o->until = o->nextAt + (e == EV_HAND || e == EV_VISIT || e == EV_CALL || e == EV_SAY ? 4000 : 20000);
  }
}

void house::reminderFired() { remHoldUntil = (millis() + 90000) | 1; }

void house::lettersReset() {
  if (!tracking) return;
  mine[S_LETTERS] = {nextVer(mine[S_LETTERS].ver), hashOf(S_LETTERS)};
  saveState();
  helloSoon = true;
}

void house::forget() {
  stop();
  tracking = false;
  codeHash = joined = taking = 0;
  settled = false;
  Preferences p;
  p.begin("house", false);
  p.clear();
  p.end();
  newId();
  palOwner = myId;
  saveState();
}

void house::debug(const char *what, uint32_t now) {
  if (!strcmp(what, "test")) Serial.printf("house: the lock's test vectors %s\n", seal::test() ? "pass" : "FAIL");
  else if (!strcmp(what, "call")) palTap(now);
  else if (!strcmp(what, "go")) palEdge(neighbor(1) ? 1 : -1, now);
  else {
    Serial.printf("house: %s, me %08lx, settled %d, taking %lx, pals %d, pal %s (%lu, owner %08lx), room %d, dark %d\n", on() ? "on" : "off",
                  (unsigned long)myId, settled, (unsigned long)taking, cfg.housePals, petAway() ? "away" : "here", (unsigned long)palVer,
                  (unsigned long)palOwner, now_.room, now_.dark);
    Member m[MAX_OTHERS];
    for (int i = 0, n = members(m); i < n; i++) {
      const Peer *p = find(m[i].id);
      Serial.printf("house: %08lx on the %s, room %d, dark %d, pal %d%s, differs:", (unsigned long)m[i].id, sideOf(m[i].id) < 0 ? "left" : "right",
                    m[i].room, m[i].dark, m[i].skin, m[i].computer ? ", a computer" : "");
      for (int s = 0; s < S_COUNT; s++)
        if (p && mine[s].hash != p->hello.d[s].hash) Serial.printf(" %d", s);
      Serial.println();
    }
  }
}
