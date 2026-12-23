// The pals of a house with several screens (house.h).
//
// One between them (PALS_ONE): a record says which screen has the pal, with a count that goes up
// each time it moves, so after a lost packet or a restart the newest record wins and there's never
// two of it, or none. It moves when she sends it or calls it, now and then by itself, and to the
// screen showing the bedroom before bedtime. If the screen it's on goes away, another one has it.
// One each (PALS_EACH): they visit each other (friends.cpp is the visit), and talk across.
#include <Arduino.h>
#include <string.h>
#include "app.h"
#include "friends.h"
#include "house.h"
#include "pet.h"
#include "settings.h"
#include "skins.h"
#include "talk.h"

namespace {

using namespace house;

// AT_HOME: nothing going on. KNOCKING: walked out, waiting for the other one to say it's in.
enum Trip : uint8_t { AT_HOME, LEAVING, KNOCKING, VISITING };
enum Goal : uint8_t { G_HAND, G_VISIT, G_GONE };  // over to another screen; there and back; it's there already
Trip trip = AT_HOME;
Goal goal = G_HAND;
uint32_t there = 0;     // where the trip goes (or went)
uint32_t cameFrom = 0;  // the screen it comes in from
uint32_t goTo = 0;      // asked to go there, until goUntil
uint32_t tripAt = 0, goUntil = 0, retryAt = 0, nextTrip = 0, nextChat = 0, calledAt = 0, beddedAt = 0, ownerGoneAt = 0;
uint32_t guestOf = 0;   // the pal visiting here lives on that one
bool called = false, wasLinked = false;
bool out = false, calledIn = false;  // out on the computer's desktop
char chatFirst[48] = "";

Member all[MAX_OTHERS];  // the others, left to right
int n_ = 0;

uint8_t mode() { return n_ ? cfg.housePals : (uint8_t)PALS_APART; }
bool mineNow() { return mode() != PALS_ONE || palOwner == me(); }
bool past(uint32_t now, uint32_t t) { return (int32_t)(now - t) >= 0; }

int skinOf(uint32_t id) {
  for (int i = 0; i < skinCount() && i < 64; i++)
    if (skinId(i) == id) return i;
  return -1;
}

void later(uint32_t now) {
  nextTrip = now + random(15, 40) * 60000UL;
  nextChat = now + random(6, 15) * 60000UL;
}

void arrive(uint32_t now) {
  trip = AT_HOME;
  petArrive(cameFrom ? sideOf(cameFrom) : 0, called ? "You called?" : nullptr, now);
  called = false;
  cameFrom = goUntil = 0;
  later(now);
  appPalMoved();
}

// Starts it walking to another screen; false: not now (try again).
bool setOff(Goal g, uint32_t to, const Here &here, uint32_t now) {
  if (here.changing) return false;
  if (friendsBusy()) {
    friendsEnd(now);
    return false;
  }
  if (g == G_GONE && (petAsleep() || here.dark)) {  // nobody to see it go
    petSetAway(true);
    return true;
  }
  appLetterDown();  // it brings the letter again, over there
  if (!petLeave(sideOf(to) > 0, now)) return false;
  trip = LEAVING;
  goal = g;
  there = to;
  tripAt = now;
  goUntil = 0;
  return true;
}

void ask(uint32_t who, uint32_t now) {
  if (calledAt && now - calledAt < 5000) return;
  calledAt = now | 1;
  char s[40];
  snprintf(s, sizeof s, "Calling %s...", petName(petSkin()));
  appNote(s, 5000);
  tell(EV_CALL, nullptr, 0, who);
}

// The pals that are out on the others, and the friends who are theirs to invite: with one pal each,
// everybody's friends are dealt out, so nobody is in two places at once.
void nextDoor() {
  uint64_t out = 0, friends = 0;
  if (mode() != PALS_APART)
    for (int i = 0; i < n_; i++)
      if (all[i].skin >= 0) out |= 1ULL << all[i].skin;
  if (mode() == PALS_EACH) {
    int of;
    const int r = rank(of);
    for (int i = 0; i < 64; i++) {  // the ones who live together come as one
      int m[2];
      if (petHousehold(i) % of != r) friends |= 1ULL << i;
      for (int k = petMates(i, m); k-- > 0;)
        if (out >> m[k] & 1) friends |= 1ULL << i;  // over there with one it lives with
    }
    friends |= out;
  }
  petSetNextDoor(friends, mode() == PALS_EACH ? out : 0);
}

void handOver(uint32_t now) {
  palVer++;
  palOwner = there;
  const uint32_t d[2] = {palVer, skinId(petSkin())};
  trip = KNOCKING;
  tripAt = now;
  cameFrom = there;
  tell(EV_HAND, d, sizeof d, there);
}

bool askGo(uint32_t to, uint32_t wait, uint32_t now) {
  goTo = to;
  goUntil = (now + 12000) | 1;
  retryAt = now + wait;
  return true;
}

void walkToward(uint32_t id, uint32_t now) { petWalkTo(sideOf(id) > 0 ? 250 : 6, now); }

void palsApart(uint32_t now) {  // the same pal can't be out on two: someone else comes out on the later one
  for (int i = 0; i < n_; i++)
    if (all[i].skin == petSkin() && all[i].id < me()) {
      petCycle(1, now);
      return;
    }
}

}  // namespace

void house::palStep(const Here &here, uint32_t now) {
  n_ = members(all);
  if ((n_ > 0) != wasLinked) {
    wasLinked = n_ > 0;
    later(now);
    retryAt = now + 2500;  // the records settle first
  }
  nextDoor();
  if (petWanted()) palTap(now);  // food for a pal that's next door
  Member m;
  switch (trip) {
    case LEAVING:
      if (petOffstage()) {
        petSetAway(true);
        const uint32_t id = skinId(petSkin());
        trip = AT_HOME;
        tripAt = now;
        cameFrom = there;  // if it has to come back
        if (!member(there, m)) return;
        if (goal == G_HAND && mode() == PALS_ONE && palOwner == me()) {
          handOver(now);
        } else if (goal == G_VISIT && mode() == PALS_EACH) {
          trip = KNOCKING;
          tell(EV_VISIT, &id, sizeof id, there);
        }
      } else if (!petLeaving() || now - tripAt > 15000) {  // she stopped it
        if (petLeaving()) petWalkTo(128, now);
        trip = AT_HOME;
        retryAt = now + 8000;
      }
      return;
    case KNOCKING:  // palAnswer moves on
      if (now - tripAt > 10000) trip = AT_HOME;
      return;
    case VISITING:
      if (mode() != PALS_EACH || !member(there, m) || now - tripAt > 120000) arrive(now);
      return;
    case AT_HOME: break;
  }
  if (!mineNow()) {
    out = false;
    if (member(palOwner, m)) {
      ownerGoneAt = 0;
      if (petAway() && m.skin >= 0 && m.skin != petSkin()) petSetSkin(m.skin, now);  // so this one knows who it's calling
    } else if (!ownerGoneAt) {
      ownerGoneAt = now | 1;
    } else if (now - ownerGoneAt > 8000) {  // the screen it was on is off: the first of the rest has it now
      int of;
      if (rank(of) == 0) {
        ownerGoneAt = 0;
        palVer++;
        palOwner = me();
      }
      return;
    }
    if (!petAway() && past(now, retryAt)) {
      retryAt = now + 1000;
      setOff(G_GONE, palOwner, here, now);
    }
    return;
  }
  if (out) {
    if (goUntil && mode() == PALS_ONE) {  // another screen called it: straight over
      out = false;
      goUntil = 0;
      there = goTo;
      handOver(now);
    }
    return;
  }
  if (petAway()) return arrive(now);
  if (mode() == PALS_APART) return;
  if (mode() == PALS_EACH && past(now, retryAt) && !friendsBusy()) palsApart(now);
  const Goal g = mode() == PALS_ONE ? G_HAND : G_VISIT;
  if (goUntil) {  // she sent it, or another one called
    if (past(now, goUntil)) goUntil = 0;
    else if (past(now, retryAt)) retryAt = now + 200, setOff(g, goTo, here, now);
    return;
  }
  // By itself: not while she's here, or anything else is going on.
  if (here.busy || here.changing || here.dark || friendsBusy() || petAsleep() || now - here.touched < 120000) return;
  if (g == G_HAND && (here.night || here.bedSoon)) {  // to bed, if that's where the bedroom is
    if (here.room == 2 || (beddedAt && now - beddedAt < 3 * 3600000UL)) return;
    for (int i = 0; i < n_; i++)
      if (all[i].room == 2 && setOff(G_HAND, all[i].id, here, now)) {
        beddedAt = now | 1;
        return;
      }
    return;
  }
  if (here.night) return;
  const bool go = past(now, nextTrip), chat = g == G_VISIT && cfg.talk && past(now, nextChat);
  if (!go && !chat) return;
  if (go) nextTrip = now + random(15, 40) * 60000UL;
  else later(now);
  const Member &to = all[random(n_)];
  if (to.dark) return;
  if (go) {
    setOff(g, to.id, here, now);
  } else if (to.id == neighbor(-1) || to.id == neighbor(1)) {  // across to the next screen
    const char *a, *b;
    talkPair(a, b);
    snprintf(chatFirst, sizeof chatFirst, "%s", a);
    tell(EV_SAY, b, min<size_t>(strlen(b), 47), to.id);
  }
}

bool house::palTap(uint32_t now) {
  if (!petAway()) return false;
  if (out) {
    calledIn = called = true;
    palComeIn();
    return true;
  }
  if (trip == KNOCKING || !linked()) return true;
  ask(trip == VISITING ? there : palOwner, now);
  return true;
}

bool house::palEdge(int side, uint32_t now) {
  if (mode() == PALS_APART) return false;
  const uint32_t to = neighbor(side);
  if (!to) return false;
  if (petAway()) return palTap(now);
  return askGo(to, 300, now);  // after the tap's own wave
}

bool house::palAway(char *line, size_t n) {
  if (!petAway()) return false;
  if (out) {
    snprintf(line, n, "%s is out for a walk", petName(petSkin()));
    return true;
  }
  Member m;
  const bool pc = member(trip == AT_HOME ? palOwner : there, m) && m.computer;
  snprintf(line, n, pc ? "%s is on the PC" : "%s is next door", petName(petSkin()));
  return true;
}

bool house::palGoOut(uint32_t now) {
  if (petAway() || trip != AT_HOME || friendsBusy()) return false;
  appLetterDown();
  petSetAway(true);
  out = true;
  return true;
}

void house::palComeIn() {
  if (!out) return;
  out = false;  // palStep lets it in
  cameFrom = 0;
}

bool house::palIsOut() { return out; }

bool house::palCalledIn() {
  const bool c = calledIn;
  calledIn = false;
  return c;
}

void house::palGuestLeft() {
  if (guestOf) tell(EV_HOME, nullptr, 0, guestOf);
  guestOf = 0;
}

uint8_t house::palEvent(Event e, uint32_t from, const uint8_t *d, size_t n, uint32_t now) {
  uint32_t v[2] = {};
  memcpy(v, d, min(n, sizeof v));
  switch (e) {
    case EV_HAND: {  // {count, pet}: it's at my door
      const int s = skinOf(v[1]);
      if (mode() != PALS_ONE || n < sizeof v || s < 0) return AN_NO;
      if (v[0] < palVer || (v[0] == palVer && palOwner != me())) return AN_NO;  // equal: a hello told me first
      palVer = v[0];
      palOwner = me();  // palStep lets it in
      if (petAway() && s != petSkin()) petSetSkin(s, now);
      cameFrom = from;
      called = calledAt && now - calledAt < 25000;
      calledAt = 0;
      return AN_YES;
    }
    case EV_CALL:
      if (mode() == PALS_EACH && guestOf == from) {  // theirs, over here: time to go home
        friendsEnd(now);
        return AN_YES;
      }
      if (mode() != PALS_ONE || (petAway() && !out) || trip != AT_HOME) return AN_NO;
      if (petAsleep()) return AN_ASLEEP;
      if (friendsBusy()) return AN_BUSY;
      askGo(from, 0, now);
      return AN_YES;
    case EV_VISIT: {  // {pet}
      const int s = skinOf(v[0]);
      if (mode() != PALS_EACH || n < 4 || s < 0 || petAway() || trip != AT_HOME || petAsleep() || friendsBusy() || appBusy()) return AN_BUSY;
      if (!friendsVisitFrom(s, sideOf(from), now)) return AN_BUSY;
      guestOf = from;
      return AN_YES;
    }
    case EV_HOME:
      if (trip != VISITING || there != from) return AN_YES;
      called = calledAt && now - calledAt < 25000;
      calledAt = 0;
      arrive(now);
      return AN_YES;
    case EV_SAY: {  // its line comes first, then this one
      char s[48];
      if (mode() != PALS_EACH || !cfg.talk || petAway() || trip != AT_HOME || petAsleep() || petTalking(now) || friendsBusy() || appBusy()) return AN_BUSY;
      snprintf(s, sizeof s, "%.*s", (int)min<size_t>(n, 47), (const char *)d);
      walkToward(from, now);
      petSay(s, now, 4000, 4800);
      return AN_YES;
    }
    default: return AN_NO;
  }
}

void house::palAnswer(Event e, uint32_t from, uint8_t a, uint32_t now) {
  char s[48];
  switch (e) {
    case EV_HAND:
      if (trip != KNOCKING || from != there) return;
      trip = AT_HOME;
      if (a == AN_YES) return;
      palVer++;  // nobody let it in: back it comes, and this record is the newest
      palOwner = me();
      return;
    case EV_VISIT:
      if (trip != KNOCKING || from != there) return;
      tripAt = now;
      trip = a == AN_YES ? VISITING : AT_HOME;
      return;
    case EV_CALL:
      if (a == AN_YES || !petAway()) return;
      calledAt = 0;
      snprintf(s, sizeof s, a == AN_ASLEEP ? "%s is asleep over there" : a == AN_BUSY ? "%s has company" : "%s didn't hear that", petName(petSkin()));
      appNote(s, 6000);
      return;
    case EV_SAY:
      if (a != AN_YES || petAway() || trip != AT_HOME) return;
      walkToward(from, now);
      petSay(chatFirst, now, 3600, 1000);
      return;
    default: return;
  }
}
