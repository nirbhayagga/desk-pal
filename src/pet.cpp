#include "pet.h"
#ifdef DESKTOP
#include "host.h"
#endif

#include <Arduino.h>
#include <Preferences.h>
#include <math.h>
#include "art.h"
#include "defaults.h"
#include "food.h"
#include "mate.h"
#include "pack.h"
#include "scene.h"
#include "settings.h"
#include "sound.h"
#include "talk.h"

namespace {

enum Mode { IDLE, WALK, ONESHOT, LOOK, PETTING, SLEEP };

int bandY = 0, bandW = 320;
int skin = 0;
Mode mode = IDLE;
float x = 0;
int targetX = 0;
bool faceLeft = false;
Act act = ACT_IDLE;
int frame = 0, loopsLeft = 0, lookDir = -1;  // lookDir: 0..15 while following a finger
uint32_t frameAt = 0, idleUntil = 0, awakeUntil = 0, lastStep = 0, nextFx = 0, nameUntil = 0, nextChat = 0;
bool sleepy = false, cold = false, party = false, rain = false, sunny = false;
bool hosting = false, holding = false, letterTap = false, toBed = false;
bool leaving = false;  // walking out to the next room
bool away = false, wantedIt = false;  // next door
int owed = -1;  // what she gave it while it was away: a dish or drink, or one of these
enum { OWE_NONE = -1, OWE_FEED = -2, OWE_SODA = -3 };
uint32_t owedAt = 0;
bool comingBack = false;
uint64_t nextDoor = 0, outThere = 0;
uint32_t walkOrderedAt = 0;  // petWalkTo: a double-tap's walk, which the tap's own release shouldn't undo
int gameX = -1;
int bedX = -1;
Hat hat = HAT_NONE;
constexpr int MAX_SKINS = 64, BED_LIFT = 8;  // 64: the home and visit sets are bitmasks
uint64_t homeSet = 1, visitSet = 0;
int8_t mates[MAX_SKINS];  // who each one lives with, or -1
Outfit outfits[MAX_SKINS];
char names[MAX_SKINS][PET_NAME_MAX + 1];
char callsHer[MAX_SKINS][sizeof cfg.owner];
bool pressed = false, pressOnPet = false;
uint32_t pressStart = 0;
Act queue[4];
int queued = 0;
int served = -1;  // the dish or drink being had (-1: the bowl, or soda)

char say[48] = "";
uint32_t sayFrom = 0, sayUntil = 0;

enum Kind : uint8_t { HEART_FX, Z_FX, CONFETTI_FX, FIZZ_FX };
struct Particle {
  bool on;
  Kind kind;
  float x, y, vx, vy;
  uint32_t until;
  uint16_t color;
};
Particle parts[32];
const uint16_t CONFETTI[] = {C_PINK, C_YELLOW, C_RAIN, C_GRASS, C_TEXT};

int petW() { return skinW(); }
int petTop() { return PET_FOOT_Y - skinH(); }
int minX() { return 4; }
int maxX() { return bandW - petW() - 4; }
int bedSpot() { return constrain(bedX - petW() / 2, minX(), maxX()); }
bool inBed() { return bedX >= 0 && (mode == SLEEP || act == ACT_WAKE) && abs((int)x - bedSpot()) < 2; }

}  // namespace

int petLoops(Act a) {
  switch (a) {
    case ACT_EAT: case ACT_DINE: return 3;
    case ACT_DRINK: return 2;
    case ACT_READ: case ACT_LOVE: return 2;
    case ACT_GAME: return 4;
    case ACT_PARTY: case ACT_WIN: return 3;
    case ACT_SHIVER: return 8;
    case ACT_SAD: return 3;
    default: return 1;
  }
}

namespace {

void play(Act a, uint32_t now) {
  if (!skinFrames(skin, a)) a = ACT_IDLE;  // an asset pack from before that animation
  if (a == ACT_GAME) faceLeft = true;     // the TV is to the left
  act = a;
  frame = 0;
  frameAt = now;
  lookDir = -1;
}

void toIdle(uint32_t now) {
  mode = IDLE;
  play(ACT_IDLE, now);
  idleUntil = now + random(3000, 8000);
}

void walkTo(int tx, Act walkAct, uint32_t now);

void toSleep(uint32_t now) {
  if (bedX >= 0 && abs((int)x - bedSpot()) >= 2 && !toBed) {  // off to bed first
    toBed = true;
    walkTo(bedSpot(), ACT_WALK, now);
    return;
  }
  toBed = false;
  mode = SLEEP;
  play(ACT_SLEEP, now);
}

void oneShot(Act a, uint32_t now) {
  mode = ONESHOT;
  loopsLeft = petLoops(a);
  play(a, now);
}

// After a walk or a one-shot: the next queued action, else idle (or back to sleep).
void next(uint32_t now) {
  if (queued) {
    const Act a = queue[0];
    for (int i = 1; i < queued; i++) queue[i - 1] = queue[i];
    queued--;
    oneShot(a, now);
    return;
  }
  if (toBed || (sleepy && (int32_t)(now - awakeUntil) >= 0)) toSleep(now);
  else toIdle(now);
}

void enqueue(Act a) {
  if (queued < 4) queue[queued++] = a;
}

void walkTo(int tx, Act walkAct, uint32_t now) {
  targetX = constrain(tx, minX(), maxX());
  if (abs(targetX - (int)x) < 2) {
    x = targetX;
    next(now);
    return;
  }
  mode = WALK;
  faceLeft = targetX < x;
  play(walkAct, now);
}

void spawn(Kind kind, float px, float py, float vx, float vy, uint32_t life, uint32_t now, uint16_t color = 0) {
  for (auto &p : parts)
    if (!p.on) {
      p = {true, kind, px, py, vx, vy, now + life, color};
      return;
    }
}

void heart(uint32_t now) { petHeartAt((int)x, now); }

void confetti(uint32_t now, int n) {
  for (int i = 0; i < n; i++)
    spawn(CONFETTI_FX, x + random(-20, petW() + 20), random(0, 12), random(-15, 16), random(25, 50), 1800, now,
          CONFETTI[random(5)]);
}

void moveParts(float dt, uint32_t now) {
  for (auto &p : parts) {
    if (!p.on) continue;
    if ((int32_t)(now - p.until) >= 0) {
      p.on = false;
      continue;
    }
    p.x += p.vx * dt;
    p.y += p.vy * dt;
    if (p.kind == CONFETTI_FX && p.y > 100) p.on = false;
  }
}

bool onPet(int sx, int sy) {
  const int top = bandY + petTop();
  return sx >= x && sx < x + petW() && sy >= top && sy < top + skinH();
}

bool glassesOn(int s, Act a) {
  const uint8_t pick = outfits[s].shades;
  return (pick == PK_ON || (pick == PK_AUTO && sunny)) && a != ACT_SLEEP && a != ACT_WAKE && a != ACT_LOVE && a != ACT_SAD && a != ACT_SHIVER;
}

void drawGlasses(const Canvas &c, const PetPoints &p, int px, int py) {
  const uint16_t k = swap16(rgb(30, 26, 40)), w = swap16(rgb(255, 255, 255));
  const int s = PET_SCALE;
  for (int e : {p.eyeL, p.eyeR}) {
    for (int ly = 0; ly < 3; ly++)
      for (int lx = -1; lx <= 2; lx++)
        if (!(ly == 2 && (lx == -1 || lx == 2))) c.block(px + (e + lx) * s, py + (p.eyeY + ly) * s, s, s, k);
    c.block(px + e * s, py + p.eyeY * s, s, s, w);
  }
  for (int lx = p.eyeL + 3; lx <= p.eyeR - 2; lx++) c.block(px + lx * s, py + p.eyeY * s, s, s, k);
}

void startWalkAndDo(Act first, Act then, uint32_t now) {
  leaving = false;
  awakeUntil = now + 60000;
  queued = 0;
  toBed = false;
  enqueue(first);
  enqueue(then);
  const int middle = mateMiddle();
  mateMeal(first, then, now);
  walkTo(middle, ACT_WALK, now);
}

void chatter(uint32_t now) {
  if (!cfg.talk || mode == SLEEP || hosting || (int32_t)(now - nextChat) < 0) return;
  nextChat = now + random(4 * 60000, 9 * 60000);
  if ((int32_t)(now - sayUntil) >= 0) {
    const int n = skinLines(skin);  // a pet with its own catchphrases says one of them now and then
    petSay(n && random(100) < 40 ? skinLine(skin, random(n)) : talkLine(TK_RANDOM), now);
  }
}


// NVS keys for a pet's outfit and name: "o" or "n" and its id, so they follow the pet, not its place in the pack.
void petKey(char *key, char kind, int s) { snprintf(key, 10, "%c%08lx", kind, (unsigned long)skinId(s)); }

int count() { return min(skinCount(), MAX_SKINS); }

// A set from a list of names or groups ("Originals, Mochi"); empty means everyone.
uint64_t setFrom(const char *list) {
  uint64_t m = 0;
  for (int s = 0; s < count(); s++) {
    if (!*list) {
      m |= 1ULL << s;
      continue;
    }
    for (const char *p = list; *p;) {
      while (*p == ' ' || *p == ',') p++;
      const char *e = p;
      while (*e && *e != ',') e++;
      int n = e - p;
      while (n && p[n - 1] == ' ') n--;
      if (n && ((!strncasecmp(p, skinNick(s), n) && !skinNick(s)[n]) || (!strncasecmp(p, skinGroup(s), n) && !skinGroup(s)[n])))
        m |= 1ULL << s;
      p = e;
    }
  }
  return m;
}

void savePairs() {
  uint32_t ids[MAX_SKINS];
  size_t n = 0;
  for (int s = 0; s < count(); s++) {  // each household as a chain of twos, so an older build reads a pair as before
    int m[2];
    const int k = petMates(s, m);
    if (k && s < m[0] && n + 2 <= MAX_SKINS) ids[n++] = skinId(s), ids[n++] = skinId(m[0]);
    if (k == 2 && s < m[0] && n + 2 <= MAX_SKINS) ids[n++] = skinId(m[0]), ids[n++] = skinId(m[1]);
  }
  Preferences p;
  p.begin("pet", false);
  if (n) p.putBytes("pairs", ids, n * 4);
  else p.remove("pairs");
  p.end();
}

void loadPairs(Preferences &p) {
  memset(mates, -1, sizeof mates);
  uint32_t ids[MAX_SKINS];
  const size_t n = p.getBytesLength("pairs");
  if (!n || n > sizeof ids || n % 8) return;
  p.getBytes("pairs", ids, n);
  for (size_t k = 0; k < n / 4; k += 2) {
    int a = -1, b = -1;
    for (int s = 0; s < count(); s++) {
      if (skinId(s) == ids[k]) a = s;
      if (skinId(s) == ids[k + 1]) b = s;
    }
    if (a >= 0 && b >= 0) petLink(mates, a, b);
  }
}

// Saved sets are lists of pet ids, so they survive a new pack; pets it doesn't know are left out.
uint64_t loadSet(Preferences &p, const char *key, const char *fallback) {
  uint32_t ids[MAX_SKINS];
  const size_t n = p.getBytesLength(key);
  if (!n || n > sizeof ids || n % 4) return setFrom(fallback);
  p.getBytes(key, ids, n);
  uint64_t m = 0;
  for (size_t k = 0; k < n / 4; k++)
    for (int s = 0; s < count(); s++)
      if (skinId(s) == ids[k]) m |= 1ULL << s;
  return m;
}

void saveSet(Preferences &p, const char *key, uint64_t m, const char *fallback) {
  if (m == setFrom(fallback)) {  // the build's default: not saved, so a new default can still reach it
    p.remove(key);
    return;
  }
  uint32_t ids[MAX_SKINS];
  size_t n = 0;
  for (int s = 0; s < count(); s++)
    if (m >> s & 1) ids[n++] = skinId(s);
  p.putBytes(key, ids, n * 4);
}

}  // namespace

void petBegin(int y, int w) {
  bandY = y;
  bandW = w;
  Preferences p;
  p.begin("pet", true);
  const uint32_t want = p.getULong("skinid", 0);
  homeSet = loadSet(p, "home", PETS_HOME);
  visitSet = loadSet(p, "visit", PETS_VISIT);
  if (!homeSet) homeSet = 1;
  loadPairs(p);
  skin = -1;
  for (int i = 0; i < count(); i++) {
    if (skinId(i) == want) skin = i;
    char key[10];
    petKey(key, 'o', i);
    const size_t n = p.getBytesLength(key);  // older versions saved fewer fields
    if (n && n <= sizeof(Outfit)) p.getBytes(key, &outfits[i], n);
    if (outfits[i].hat >= petHatPicks()) outfits[i].hat = HP_AUTO;
    petKey(key, 'n', i);
    if (p.isKey(key)) snprintf(names[i], sizeof names[i], "%s", p.getString(key).c_str());
    petKey(key, 'h', i);
    if (p.isKey(key)) snprintf(callsHer[i], sizeof callsHer[i], "%s", p.getString(key).c_str());
  }
  p.end();
  if (skin < 0 || !(homeSet >> skin & 1)) skin = __builtin_ctzll(homeSet);  // the first pet that lives here
  x = (bandW - petW()) / 2;
  nextChat = millis() + 90000;
  toIdle(millis());
}

void petSetSleepy(bool s) { sleepy = s; }
void petSetCold(bool c) { cold = c; }
void petSetParty(bool p) { party = p; }
void petSetHat(Hat h) { hat = h; }
void petSetWeather(bool r, bool s) {
  rain = r;
  sunny = s;
}
void petSetBed(int bx) {
  if (bx == bedX) return;
  bedX = bx;
  toBed = false;
  if (mode == SLEEP) mode = IDLE;  // wakes where it is; goes back to sleep in the new spot
}

void petSetAway(bool a) {
  away = a;
  leaving = holding = letterTap = toBed = pressed = hosting = false;
  queued = 0;
  lookDir = -1;
  sayFrom = sayUntil = 0;
  for (auto &p : parts) p.on = false;
  mode = IDLE;
  act = ACT_IDLE;
  frame = 0;
}

bool petAway() { return away; }

void petArrive(int side, const char *line, uint32_t now) {
  petSetAway(false);
  comingBack = true;
  petEnterFrom(side, now);
  comingBack = false;
  const int o = owed;
  owed = OWE_NONE;
  if (o != OWE_NONE && now - owedAt < 30000) {
    if (o == OWE_FEED) petFeed(now);
    else if (o == OWE_SODA) petSoda(now);
    else petServe(o, now);
  } else if (cfg.talk && !sleepy) {
    petSay(line ? line : talkLine(TK_HELLO), now, 3500, 1200);
  }
}

bool petWanted() {
  const bool w = wantedIt;
  wantedIt = false;
  return w;
}

static bool owe(int what, uint32_t now) {  // true: it's next door, so it comes over for this
  if (!away) return false;
  owed = what;
  owedAt = now;
  return wantedIt = true;
}

void petSetNextDoor(uint64_t friends, uint64_t out) {
  nextDoor = friends;
  outThere = out;
}
uint64_t petNextDoor() { return nextDoor; }
uint64_t petOutThere() { return outThere; }

int petMate(int s) { return s >= 0 && s < MAX_SKINS ? mates[s] : -1; }

void petSetMates(const int8_t with[64]) {
  if (!memcmp(mates, with, sizeof mates)) return;
  memcpy(mates, with, sizeof mates);
  savePairs();
}

// Everyone in s's household, s first.
static int ring(const int8_t with[MAX_SKINS], int s, int out[HOUSEHOLD]) {
  int n = 0;
  for (int k = s; k >= 0 && k < MAX_SKINS && n < HOUSEHOLD; k = with[k]) {
    out[n++] = k;
    if (with[k] == s) break;
  }
  return n;
}

static void setRing(int8_t with[MAX_SKINS], const int *m, int n) {
  for (int k = 0; k < n; k++) with[m[k]] = n > 1 ? m[(k + 1) % n] : -1;
}

int petMates(int s, int out[2]) {
  if (s < 0 || s >= MAX_SKINS) return 0;
  int m[HOUSEHOLD];
  const int n = ring(mates, s, m) - 1;
  for (int k = 0; k < n; k++) out[k] = m[k + 1];
  if (n == 2 && out[0] > out[1]) {
    const int t = out[0];
    out[0] = out[1];
    out[1] = t;
  }
  return n;
}

int petHousehold(int s) {
  int m[2], low = s;
  for (int k = petMates(s, m); k-- > 0;) low = min(low, m[k]);
  return low;
}

void petLink(int8_t with[MAX_SKINS], int a, int b) {
  if (a < 0 || b < 0 || a >= MAX_SKINS || b >= MAX_SKINS || a == b) return;
  int all[2 * HOUSEHOLD];
  const int na = ring(with, a, all);
  for (int k = 0; k < na; k++)
    if (all[k] == b) return;  // together already
  const int nb = ring(with, b, all + na);
  if (na + nb <= HOUSEHOLD) setRing(with, all, na + nb);
}

void petUnlink(int8_t with[MAX_SKINS], int a) {
  if (a < 0 || a >= MAX_SKINS) return;
  int m[HOUSEHOLD];
  const int n = ring(with, a, m);
  setRing(with, m + 1, n - 1);
  with[a] = -1;
}

void petPair(int a, int b) {
  if (a < 0 || a >= count() || b >= count() || a == b) return;
  int8_t with[MAX_SKINS];
  memcpy(with, mates, sizeof with);
  int m[HOUSEHOLD];
  const int n = ring(with, a, m);
  if (b >= 0) {
    for (int k = 1; k < n; k++)
      if (m[k] == b) return;  // they live together already
    int there[HOUSEHOLD];
    if (ring(with, b, there) >= HOUSEHOLD) return;  // no room
  }
  petUnlink(with, a);
  if (b >= 0) petLink(with, a, b);
  petSetMates(with);
}

void petCelebrate(uint32_t now) {
  if (away) return;
  awakeUntil = now + 60000;
  queued = 0;
  toBed = false;
  oneShot(ACT_WIN, now);
  mateJoin(ACT_WIN, now);
  confetti(now, 14);
  for (int i = 0; i < 3; i++) heart(now);
}

void petFeed(uint32_t now) {
  if (owe(OWE_FEED, now)) return;
  served = -1;
  startWalkAndDo(ACT_EAT, ACT_HAPPY, now);
  if (cfg.talk) petSay(talkLine(TK_FED), now, 4000, 4500);
}

void petSoda(uint32_t now) {
  if (owe(OWE_SODA, now)) return;
  served = foodSoda();
  const bool wanted = cravingServed(served, now);
  startWalkAndDo(ACT_DRINK, wanted ? ACT_LOVE : ACT_HAPPY, now);
  if (cfg.talk) petSay(wanted ? talkServe(served, true) : talkLine(TK_SODA), now, 4000, 5000);
}

void petServe(int item, uint32_t now) {
  if (item < 0 || item >= foodCount() || owe(item, now)) return;
  served = item;
  const bool wanted = cravingServed(item, now);
  startWalkAndDo(food(item).kind == FOOD_DISH ? ACT_DINE : ACT_DRINK, wanted ? ACT_LOVE : ACT_HAPPY, now);
  petSay(talkServe(item, wanted), now, 4500, 4500);  // even with bubbles off: she picked it
  if (wanted)
    for (int i = 0; i < 4; i++) heart(now);
}

void petDeliver(uint32_t now) {
  if (away) return;
  leaving = false;
  awakeUntil = now + 90000;
  queued = 0;
  toBed = false;
  holding = true;
  if (x > -petW() && x < bandW) x = random(2) ? -petW() : bandW;  // walk in from off screen (or it's just on its way in)
  walkTo((bandW - petW()) / 2, ACT_CARRY, now);
  petSay(talkLine(TK_LETTER), now, 8000, 2500);
  sound::play(sound::LETTER);
}

void petHoldLetter(bool h) { holding = h; }

bool petLetterTapped() {
  const bool t = letterTap;
  letterTap = false;
  return t;
}

void petEnter(uint32_t now) { petEnterFrom(0, now); }

void petEnterFrom(int side, uint32_t now) {
  if (away) return;
  queued = 0;
  toBed = false;
  leaving = false;
  x = side < 0 ? -petW() : side > 0 ? bandW : random(2) ? -petW() : bandW;
  walkTo((bandW - petW()) / 2 + random(-50, 51), holding ? ACT_CARRY : ACT_WALK, now);
  mateEnter(side, comingBack, now);
}

bool petLeave(bool right, uint32_t now, bool carry) {
  if (mode == SLEEP || hosting || (holding && !carry) || leaving || away) return false;
  queued = 0;
  toBed = false;
  leaving = true;
  targetX = right ? bandW + 2 : -petW() - 2;  // past the edge: walkTo would stop at it
  mode = WALK;
  faceLeft = !right;
  play(holding ? ACT_CARRY : ACT_WALK, now);  // an unread letter comes along to the next room
  mateLeave(right, now);
  return true;
}

bool petLeaving() { return leaving; }
bool petOffstage() { return leaving && (x <= -petW() || x >= bandW) && mateOffstage(); }

void petSetGame(int gx) { gameX = gx; }

void petAct(int a, uint32_t now) {
  if (away || a < 0 || a >= ACT_COUNT || a == ACT_LOOK || a == ACT_WALK) return;
  leaving = false;
  awakeUntil = now + 60000;
  queued = 0;
  toBed = false;
  if (a == ACT_DRINK) served = -1;  // a soda, not the last thing she gave it
  oneShot((Act)a, now);
  mateJoin((Act)a, now);
  if (a == ACT_PARTY || a == ACT_WIN) confetti(now, 12);
  if (a == ACT_LOVE) for (int i = 0; i < 3; i++) heart(now);
}

void petReset(uint32_t now) {
  Preferences p;
  p.begin("pet", false);
  p.clear();
  p.end();
  for (int i = 0; i < MAX_SKINS; i++) {
    outfits[i] = Outfit();
    names[i][0] = callsHer[i][0] = 0;
  }
  homeSet = setFrom(PETS_HOME);
  visitSet = setFrom(PETS_VISIT);
  memset(mates, -1, sizeof mates);
  if (!homeSet) homeSet = 1;
  petSetSkin(__builtin_ctzll(homeSet), now);
}

uint64_t petHomeSet() { return homeSet; }
uint64_t petVisitSet() { return visitSet; }

void petSetSets(uint64_t home, uint64_t visit) {
  const uint64_t all = count() >= 64 ? ~0ULL : (1ULL << count()) - 1;
  home &= all;
  visit &= all;
  if (!home) return;
  homeSet = home;
  visitSet = visit;
  Preferences p;
  p.begin("pet", false);
  saveSet(p, "home", homeSet, PETS_HOME);
  saveSet(p, "visit", visitSet, PETS_VISIT);
  p.end();
  if (!(homeSet >> skin & 1)) petSetSkin(__builtin_ctzll(homeSet), millis());
}

void petCycle(int dir, uint32_t now) {
  if (away) {  // calls it over first
    wantedIt = true;
    return;
  }
  for (int k = 1; k <= count(); k++) {
    const int s = ((skin + dir * k) % count() + count()) % count();
    if ((homeSet >> s & 1) && !(outThere >> s & 1)) {
      if (s != skin) petSetSkin(s, now);
      return;
    }
  }
}

void petSetSkin(int s, uint32_t now) {
  pressed = false;
  lookDir = -1;
  skin = ((s % count()) + count()) % count();
  Preferences p;
  p.begin("pet", false);
  p.putULong("skinid", skinId(skin));
  p.end();
  if (away) return;
  x = constrain((int)x, minX(), maxX());
  nameUntil = now + 2500;
  awakeUntil = now + 60000;
  queued = 0;
  toBed = false;
  oneShot(ACT_WAVE, now);
  confetti(now, 10);
}

int petSkin() { return skin; }

void petHost(bool on) { hosting = on && !away; }

void petWalkTo(int tx, uint32_t now) {
  if (away) return;
  leaving = false;
  walkOrderedAt = now;
  awakeUntil = now + 60000;
  queued = 0;
  toBed = false;
  walkTo(tx, ACT_WALK, now);
}

int petX() { return away ? -1000 : (int)x; }
bool petAsleep() { return mode == SLEEP && !away; }
int petGoal() { return away ? -1000 : mode == WALK && !leaving ? targetX : (int)x; }
bool petSleepTime(uint32_t now) { return sleepy && (int32_t)(now - awakeUntil) >= 0; }
bool petIsCold() { return cold; }
bool petIsFree(uint32_t now) { return !away && mode == IDLE && act == ACT_IDLE && !leaving && !hosting && !holding && !toBed && !petSleepTime(now); }
void petPlace(int px) { x = constrain(px, minX(), maxX()); }

void petStir(uint32_t now) {
  awakeUntil = now + 60000;
  toBed = false;
}

int petDirFrom(int left, int sx, int sy) {  // 0 = up, clockwise, 16 steps
  const float fx = left + petW() / 2.0f, fy = bandY + petTop() + 30;
  float deg = atan2f(sx - fx, -(sy - fy)) * 180.0f / PI;
  if (deg < 0) deg += 360;
  return (int)lroundf(deg / 22.5f) % 16;
}

void petHeartAt(int left, uint32_t now) {
  spawn(HEART_FX, left + petW() / 2 - 7 + random(-16, 17), petTop() + 24, random(-10, 11), -28, 1500, now);
}

void petZAt(int left, int lift, uint32_t now) { spawn(Z_FX, left + petW() * 0.65f, petTop() + 26 - lift, 7, -10, 2600, now); }

void petSay(const char *s, uint32_t now, uint32_t ms, uint32_t delay) {
  if (away) {
#ifdef DESKTOP
    host::palSays(s, ms, delay);  // if it's out on the computer's desktop
#endif
    return;
  }
  snprintf(say, sizeof say, "%s", s);
  sayFrom = now + delay;
  sayUntil = sayFrom + ms;
}

void petHush() { sayUntil = sayFrom = 0; }

Outfit petOutfit(int s) { return s >= 0 && s < MAX_SKINS ? outfits[s] : Outfit(); }

void petSetOutfit(int s, const Outfit &o, uint32_t now) {
  if (s < 0 || s >= MAX_SKINS) return;
  outfits[s] = o;
  Preferences p;
  p.begin("pet", false);
  char key[10];
  petKey(key, 'o', s);
  p.putBytes(key, &o, sizeof o);
  p.end();
  awakeUntil = now + 60000;  // wakes up to show it off
}

int petHatPicks() { return HP_COUNT + assets::extraCount(assets::EX_HAT); }
const char *petHatName(int pick) {
  const int e = pick >= HP_COUNT ? assets::extraNth(assets::EX_HAT, pick - HP_COUNT) : -1;
  return e >= 0 ? assets::extra(e).label : "";
}

PropId petHatProp(int s, Act a) {
  if (a == ACT_PARTY || a == ACT_WIN) return PROP_COUNT;  // they bring their own hats
  if (petOutfit(s).hat >= HP_COUNT) {  // one the pack adds
    const int e = assets::extraNth(assets::EX_HAT, petOutfit(s).hat - HP_COUNT);
    if (e >= 0) return propExtra(e);
  }
  switch (petOutfit(s).hat) {
    case HP_NONE: return PROP_COUNT;
    case HP_SANTA: return PROP_SANTA;
    case HP_WITCH: return PROP_WITCH;
    case HP_PARTY: return PROP_PARTY;
    case HP_HEARTS: return PROP_HEARTS;
    case HP_NIGHTCAP: return PROP_NIGHTCAP;
    case HP_LEPRECHAUN: return PROP_LEPRECHAUN;
    case HP_BUNNY: return PROP_BUNNY;
    case HP_FLOWERS: return PROP_FLOWERS;
    case HP_SHOWGIRL: return PROP_SHOWGIRL;
    default: break;  // auto: the holiday's hat
  }
  switch (hat) {
    case HAT_SANTA: return PROP_SANTA;
    case HAT_WITCH: return PROP_WITCH;
    case HAT_PARTY: return PROP_PARTY;
    case HAT_HEARTS: return PROP_HEARTS;
    case HAT_LEPRECHAUN: return PROP_LEPRECHAUN;
    case HAT_BUNNY: return PROP_BUNNY;
    case HAT_FLOWERS: return PROP_FLOWERS;
    default: return a == ACT_SLEEP ? PROP_NIGHTCAP : PROP_COUNT;
  }
}

const char *petCustomName(int s) { return s >= 0 && s < MAX_SKINS ? names[s] : ""; }
const char *petName(int s) { return petCustomName(s)[0] ? names[s] : skinNick(s); }

void petSetName(int s, const char *name, uint32_t now) {
  if (s < 0 || s >= MAX_SKINS) return;
  snprintf(names[s], sizeof names[s], "%s", strcmp(name, skinNick(s)) ? name : "");
  Preferences p;
  p.begin("pet", false);
  char key[10];
  petKey(key, 'n', s);
  if (names[s][0]) p.putString(key, names[s]);
  else p.remove(key);
  p.end();
  if (s == skin) nameUntil = now + 3000;
}

const char *petCallsHer(int s) { return s >= 0 && s < MAX_SKINS ? callsHer[s] : ""; }

void petSetCallsHer(int s, const char *name) {
  if (s < 0 || s >= MAX_SKINS || !strcmp(name, callsHer[s])) return;
  snprintf(callsHer[s], sizeof callsHer[s], "%s", name);
  Preferences p;
  p.begin("pet", false);
  char key[10];
  petKey(key, 'h', s);
  if (callsHer[s][0]) p.putString(key, callsHer[s]);
  else p.remove(key);
  p.end();
}

bool petEating() { return act == ACT_EAT; }
bool petDrinking() { return act == ACT_DRINK && (served < 0 || served == foodSoda()); }

void petTouch(bool down, int sx, int sy, uint32_t now) {
  if (away) return;
  if (down && !pressed) {
    pressed = true;
    pressStart = now;
    pressOnPet = onPet(sx, sy);
    awakeUntil = now + 60000;  // any touch wakes it for a minute
    toBed = false;
  }
  if (down) {
    if (pressOnPet) {  // petting: happy face, hearts
      if (mode != PETTING) {
        mode = PETTING;
        play(ACT_PETTED, now);
      }
      if ((int32_t)(now - nextFx) >= 0) {
        heart(now);
        nextFx = now + 350;
      }
    } else {  // follow the finger
      mode = LOOK;
      lookDir = petDirFrom((int)x, sx, sy);
    }
    return;
  }
  if (pressed) {  // just let go
    pressed = false;
    lookDir = -1;
    if (now - walkOrderedAt > 250) queued = 0;
    const bool tap = now - pressStart < 350;
    if (pressOnPet && tap && holding) {
      letterTap = true;  // main opens the letter
      holding = false;
      oneShot(ACT_HAPPY, now);
    } else if (pressOnPet) {
      oneShot(tap ? ACT_HAPPY : ACT_LOVE, now);
      sound::play(sound::CHIRP, 0.7f + skinId(skin) % 64 / 80.0f);  // each pal's own voice
      if (tap)
        for (int i = 0; i < 3; i++) heart(now);
      if (!tap && cfg.talk && random(3) == 0) petSay(talkLine(TK_PETTED), now, 3500);
    } else if (tap) {
      if (now - walkOrderedAt > 250) oneShot(ACT_WAVE, now);
    } else {
      toIdle(now);
    }
  }
}

void petUpdate(uint32_t now) {
  const float dt = lastStep ? (now - lastStep) / 1000.0f : 0;
  lastStep = now;
  moveParts(dt, now);
  if (away) return;
  const bool wantSleep = petSleepTime(now);

  // Animation frames (looks have no timing).
  if (lookDir < 0) {
    const uint16_t ms = skinMs(skin, act, frame);
    if (ms && now - frameAt >= ms) {
      frameAt = now;
      if (++frame >= skinFrames(skin, act)) {
        frame = 0;
        if (mode == ONESHOT && --loopsLeft <= 0) next(now);
      }
    }
  }

  // Behavior.
  switch (mode) {
    case IDLE:
      if (leaving && abs(targetX - (int)x) >= 2) {  // she stopped it on its way out (a touch): on it goes, after the others
        mode = WALK;
        faceLeft = targetX < x;
        play(holding ? ACT_CARRY : ACT_WALK, now);
      } else if (leaving) {
        idleUntil = now + 1000;  // out of sight, waiting for the next room
      } else if (wantSleep) {
        toSleep(now);
      } else if (hosting) {
        idleUntil = now + 2000;
      } else if ((int32_t)(now - idleUntil) >= 0) {
        const int roll = random(100);
        if (cold && roll < 20) {
          oneShot(ACT_SHIVER, now);
        } else if (party && roll < 30) {
          oneShot(ACT_PARTY, now);
          confetti(now, 10);
        } else if (gameX >= 0 && roll < 60 && skinFrames(skin, ACT_GAME)) {  // the game room: play a while
          enqueue(ACT_GAME);
          walkTo(constrain(gameX - petW() / 2 - (mateCount() ? 16 : 0), minX(), maxX()), ACT_WALK, now);  // room for two
        } else if (roll < 65) {
          const int tx = random(minX(), maxX() + 1);
          if (abs(tx - (int)x) > 30) walkTo(tx, ACT_WALK, now);
          else toIdle(now);
        } else if (roll < 72) {
          oneShot(ACT_WAVE, now);
        } else if (roll < 78) {
          oneShot(ACT_PETTED, now);
        } else {
          idleUntil = now + random(3000, 6000);
        }
      }
      break;
    case WALK: {
      const float speed = act == ACT_CARRY ? 55.0f : 42.0f;
      const float step = speed * dt * (targetX > x ? 1 : -1);
      x += step;
      if ((step > 0 && x >= targetX) || (step < 0 && x <= targetX)) {
        x = targetX;
        next(now);
      }
      break;
    }
    case SLEEP:
      if (!wantSleep) {
        oneShot(ACT_WAKE, now);
      } else if ((int32_t)(now - nextFx) >= 0) {
        petZAt((int)x, inBed() ? BED_LIFT : 0, now);
        nextFx = now + 1400;
      }
      break;
    default:
      break;
  }
  chatter(now);
}

void petDrawPal(TFT_eSprite &band, const PalLook &l, uint32_t now) {
  const Canvas c{(uint16_t *)band.getPointer(), band.width(), band.height()};
  const Act a = l.act;
  const bool flip = l.flip;
  const int px = l.x, py = l.y;
  uint32_t &fxAt = *l.fxAt;
  skinDraw(l.skin, a, l.frame, flip, c.p, c.w, c.h, px, py);

  // Props on top, placed by the frame's anchor points.
  const PetPoints p = skinPoints(l.skin, a, l.frame, flip);
  const int s = PET_SCALE;
  const uint8_t scarf = outfits[l.skin].scarf;
  if (!skinNoScarf(l.skin) && (scarf == PK_ON || (scarf == PK_AUTO && cold))) putProp(c, PROP_SCARF, px + p.neckX * s, py + p.neckY * s, flip);
  if (glassesOn(l.skin, a)) drawGlasses(c, p, px, py);
  const PropId h = petHatProp(l.skin, a);
  if (h != PROP_COUNT) putProp(c, h, px + p.headX * s, py + p.headY * s, flip);
  if (rain && a != ACT_SLEEP && h == PROP_COUNT && !sceneIndoors()) putProp(c, PROP_UMBRELLA, px + p.headX * s, py + (p.headY + 1) * s);
  if (l.letter && a != ACT_CARRY && a != ACT_READ && a != ACT_SLEEP && a != ACT_EAT && a != ACT_DRINK && a != ACT_DINE)
    putProp(c, PROP_ENVELOPE, px + p.handX * s, py + p.handY * s);
  if (l.bedX >= 0) sceneBedFront(c, l.bedX);  // tucked in
  if (a == ACT_DRINK) {
    const int cx = px + p.midX * s, cy = py + p.midY * s;
    const int item = served >= 0 ? served : foodSoda();
    putProp(c, food(item).icon, cx, cy);
    const uint8_t tags = food(item).tags;
    if ((tags & (FT_FIZZ | FT_HOT)) && (int32_t)(now - fxAt) >= 0) {
      if (tags & FT_FIZZ) spawn(FIZZ_FX, cx + random(-3, 6), cy - 10, random(-6, 7), -32, 650, now, random(2) ? C_TEXT : C_PINK);
      else spawn(FIZZ_FX, cx + random(-4, 5), cy - 12, random(-3, 4), -18, 900, now, C_DIM);  // steam
      fxAt = now + (tags & FT_FIZZ ? 140 : 260);
    }
  }
  if (a == ACT_DINE && served >= 0) {  // a little table in front, the dish on it
    const int tx = px + 16 * s, ty = py + 30 * s;
    putProp(c, PROP_TABLE, tx, ty);
    putProp(c, food(served).icon, tx, ty + 3);
  }
}

void petDraw(TFT_eSprite &band, uint32_t now) {
  const Canvas c{(uint16_t *)band.getPointer(), band.width(), band.height()};
  if (!away) {
    const bool looking = lookDir >= 0, bed = inBed();
    PalLook l;
    l.skin = skin;
    l.act = looking ? ACT_LOOK : act;
    l.frame = looking ? skinLookFrame(lookDir) : frame;
    l.flip = faceLeft && (l.act == ACT_WALK || l.act == ACT_CARRY);
    l.x = (int)x;
    l.y = petTop() - (bed ? BED_LIFT : 0);
    l.bedX = bed ? bedX : -1;
    l.letter = holding;
    l.fxAt = &nextFx;
    petDrawPal(band, l, now);
  }

  for (auto &q : parts) {
    if (!q.on) continue;
    if (q.kind == Z_FX) {
      outlinedText(band, "z", (int)q.x, (int)q.y, 2, C_DIM);
    } else if (q.kind == HEART_FX) {
      drawHeartOutlined(c, (int)q.x, (int)q.y, 2, C_PINK);
    } else if (q.kind == FIZZ_FX) {
      c.fillRect((int)q.x, (int)q.y, 2, 2, q.color);
    } else {
      c.fillRect((int)q.x, (int)q.y, 3, 3, q.color);
    }
  }
}

bool petTalking(uint32_t now) { return say[0] && (int32_t)(now - sayFrom) >= 0 && (int32_t)(now - sayUntil) < 0; }

void petDrawName(TFT_eSprite &band, int s, int headX, int headY) {
  const char *name = petName(s);
  band.setTextSize(1);
  const int w = band.textWidth(name);
  outlinedText(band, name, constrain(headX - w / 2, 2, bandW - w - 2), max(1, headY - 20), 1, C_YELLOW);
}

void petDrawBubble(TFT_eSprite &band, uint32_t now) {
  if (away) return;
  const bool talking = petTalking(now);
  const Act a = lookDir >= 0 ? ACT_LOOK : act;
  const int f = lookDir >= 0 ? skinLookFrame(lookDir) : frame;
  const PetPoints p = skinPoints(skin, a, f, faceLeft && (a == ACT_WALK || a == ACT_CARRY));
  const int headX = (int)x + p.headX * PET_SCALE, headY = petTop() - (inBed() ? BED_LIFT : 0) + p.headY * PET_SCALE;
  if (talking) {
    drawBubble(band, say, headX, headY);
    return;
  }
  if (mateTalking(now)) return;  // its bubble goes there
  const int want = craving();
  if (want >= 0 && mode != SLEEP && cravingBubble(now) && (act == ACT_IDLE || act == ACT_WALK || act == ACT_LOOK)) {
    // a thought bubble: two puffs up from the head, then a cloud with what it wants
    const Canvas c{(uint16_t *)band.getPointer(), band.width(), band.height()};
    const bool right = headX < bandW - 60;
    const int bx = constrain(right ? headX + 14 : headX - 54, 2, bandW - 42), by = max(1, headY - 34);
    band.fillCircle(right ? headX + 6 : headX - 6, headY - 4, 2, C_TEXT);
    band.fillCircle(right ? headX + 11 : headX - 11, headY - 10, 3, C_TEXT);
    band.fillRoundRect(bx, by, 40, 30, 9, C_TEXT);
    band.drawRoundRect(bx, by, 40, 30, 9, C_DIM);
    const FoodItem &f = food(want);
    putProp(c, f.icon, bx + 20, f.kind == FOOD_DISH ? by + 26 : by + 15);
    return;
  }
  if ((int32_t)(now - nameUntil) < 0 || outfits[skin].tag == TAG_ALWAYS) petDrawName(band, skin, headX, headY);
}
