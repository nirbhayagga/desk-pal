#include "friends.h"

#include "defaults.h"

#include <Arduino.h>
#include "art.h"
#include "draw.h"
#include "house.h"
#include "mate.h"
#include "pet.h"
#include "skins.h"
#include "talk.h"

namespace {

struct Guest {
  bool on = false, walking = false, leaving = false;
  int skin = 0;
  float x = 0;
  int target = 0;
  bool faceLeft = false;
  Act act = ACT_IDLE;
  int frame = 0, loops = 0;  // loops: one-shot repeats left; 0 keeps repeating
  uint32_t frameAt = 0;
  char say[40] = "";
  uint32_t sayFrom = 0, sayUntil = 0;
};
Guest guests[4];

enum What : uint8_t { NOTHING, VISIT, PARTY };
What what = NOTHING;
int step = 0, activity = 0, nLines = 0, lineIdx = 0;
uint32_t stepAt = 0, endAt = 0, nextVisit = 0, nextLine = 0, nextConfetti = 0;
bool allowed = false, holiday = false;
int doorSide = 0;  // the guest is the other board's pal, and that's where it lives: -1 left, 1 right
const char *const *lines = nullptr;
const char *pairA = "", *pairB = "";

const int W = 64, TOP = PET_FOOT_Y - 76;  // skinW() and skinH(): every pet frame is 32x38 at 2x

void play(Guest &g, Act a, int loops, uint32_t now) {
  g.act = a;
  g.frame = 0;
  g.frameAt = now;
  g.loops = loops;
  g.walking = false;
}

void walk(Guest &g, int tx, uint32_t now) {
  g.target = tx;
  g.faceLeft = tx < g.x;
  g.walking = true;
  g.act = ACT_WALK;
  g.frame = 0;
  g.frameAt = now;
}

void say(Guest &g, const char *s, uint32_t now, uint32_t delay = 0, uint32_t ms = 4500) {
  snprintf(g.say, sizeof g.say, "%s", s);
  g.sayFrom = now + delay;
  g.sayUntil = g.sayFrom + ms;
}

bool allHome() {
  for (auto &g : guests)
    if (g.on) return false;
  return true;
}

void leaveAll(uint32_t now) {
  for (auto &g : guests)
    if (g.on && !g.leaving) {
      g.leaving = true;
      walk(g, (doorSide ? doorSide < 0 : g.x + W / 2 < 160) ? -W - 4 : 324, now);
    }
}

void doorShut() {  // the other board's pal is gone from here: it can come in over there
  if (doorSide) house::palGuestLeft();
  doorSide = 0;
}

void finish() {
  what = NOTHING;
  petHost(false);
  doorShut();
}

void visitors(Act a, int loops, uint32_t now) {  // the guest, and the one it lives with if that came too
  play(guests[0], a, loops, now);
  if (guests[1].on) play(guests[1], a, loops, now + random(120, 450));
}

String hello(int skin, bool two) { return two ? String("Hi, you two!") : String("Hi, ") + petName(skin) + "!"; }

void stepVisit(uint32_t now) {
  Guest &g = guests[0];
  switch (step) {
    case 0:  // walking in
      if (g.walking || (guests[1].on && guests[1].walking)) return;
      say(g, hello(petSkin(), mateCount() > 0).c_str(), now);
      visitors(ACT_WAVE, 2, now);
      petAct(ACT_WAVE, now);
      petSay(hello(g.skin, guests[1].on).c_str(), now, 4000, 2200);
      step = 1;
      stepAt = now + 4800;
      return;
    case 1:  // something together
      if ((int32_t)(now - stepAt) < 0) return;
      activity = random(4);
      if (activity == 0) {
        say(g, "Want a " SODA "?", now);
        petSay("Always!", now, 3500, 2200);
        visitors(ACT_DRINK, 2, now);
        petAct(ACT_DRINK, now);
      } else if (activity == 1) {
        say(g, "Let's play!", now);
        petSay("Yay!", now, 3000, 1800);
        visitors(ACT_HAPPY, 4, now);
        petAct(ACT_PARTY, now);
      } else if (activity == 2) {
        say(g, "Hug?", now);
        petSay("Hug!", now, 3000, 1600);
        visitors(ACT_LOVE, 4, now);
        petAct(ACT_LOVE, now);
      } else {
        talkPair(pairA, pairB);
        say(g, pairA, now);
        petSay(pairB, now, 3500, 2500);
        visitors(ACT_PETTED, 4, now);
      }
      step = 2;
      stepAt = now + 7500;
      return;
    case 2:  // goodbye
      if ((int32_t)(now - stepAt) < 0) return;
      say(g, talkLine(TK_BYE), now);
      visitors(ACT_WAVE, 2, now);
      petAct(ACT_WAVE, now);
      petSay("See you!", now, 3000, 1600);
      step = 3;
      stepAt = now + 3200;
      return;
    case 3:
      if ((int32_t)(now - stepAt) < 0) return;
      leaveAll(now);
      step = 4;
      return;
    default:
      if (allHome()) finish();
      return;
  }
}

void stepParty(uint32_t now) {
  if (step == 0) {  // everyone walks to their spot
    bool arrived = true;
    for (auto &g : guests)
      if (g.on && g.walking) arrived = false;
    if (!arrived) return;
    for (auto &g : guests)
      if (g.on) play(g, ACT_PARTY, 0, now + random(0, 400));
    petAct(ACT_PARTY, now);
    step = 1;
    nextLine = now + 600;
    return;
  }
  if (step == 1) {
    if (endAt && (int32_t)(now - endAt) >= 0) {
      for (auto &g : guests)
        if (g.on) {
          play(g, ACT_WAVE, 2, now);
          say(g, talkLine(TK_BYE), now, random(0, 800), 2500);
        }
      step = 2;
      stepAt = now + 2600;
      return;
    }
    if (nLines && (int32_t)(now - nextLine) >= 0) {  // they take turns saying something
      const int who = lineIdx % 5;
      const char *s = lines[lineIdx % nLines];
      if (who == 2) petSay(s, now, 2800);
      else {
        Guest &g = guests[who < 2 ? who : who - 1];
        if (g.on) say(g, s, now, 0, 2800);
        else mateSay(s, now, 2800);
      }
      lineIdx++;
      nextLine = now + 3000;
    }
    if ((int32_t)(now - nextConfetti) >= 0) {
      petAct(ACT_PARTY, now);
      nextConfetti = now + 2400;
    }
    return;
  }
  if (step == 2 && (int32_t)(now - stepAt) >= 0) {
    leaveAll(now);
    step = 3;
    return;
  }
  if (step == 3 && allHome()) finish();
}

}  // namespace

void friendsAllow(bool ok, bool hol, uint32_t now) {
  if (ok && !allowed) nextVisit = now + random(20, 60) * 60000UL;
  allowed = ok;
  holiday = hol;
  if (!ok || what != NOTHING || (int32_t)(now - nextVisit) < 0) return;
  if (holiday) {
    static const char *const CHEER[] = {"Woohoo!", "Party time!", "Happy holidays!", "Yay!", "Best day ever!"};
    friendsParty(now, 25000, CHEER, 5);
    nextVisit = now + random(60, 120) * 60000UL;
  } else {
    friendsVisit(now);
    nextVisit = now + random(90, 180) * 60000UL;
  }
}

static uint64_t livesHere() {  // the pal that's out, and the ones it lives with
  int m[2];
  uint64_t set = 1ULL << petSkin();
  for (int k = petMates(petSkin(), m); k-- > 0;) set |= 1ULL << m[k];
  return set;
}

// A friend for a visit: one from the visit set, or a roommate if none of them can come.
static int pickGuest() {
  const uint64_t me = livesHere(), there = petNextDoor();  // the other board invites those
  uint64_t pool = petVisitSet() & ~me & ~there;
  if (!pool) pool = petHomeSet() & ~me & ~there;
  const int n = __builtin_popcountll(pool);
  if (!n) return -1;
  for (int k = random(n), s = 0; s < 64; s++)
    if ((pool >> s & 1) && k-- == 0) return s;
  return -1;
}

static bool comeIn(int skin, int side, uint32_t now) {
  if (skin < 0 || petAsleep() || petAway()) return false;
  friendsHush();
  doorShut();
  for (auto &g : guests) g.on = false;
  Guest &g = guests[0];
  g = Guest();
  g.on = true;
  g.skin = skin;
  doorSide = side;
  // One it lives with comes too, unless that one is here already or out somewhere else.
  int theirs[2], c = -1;
  for (int k = petMates(skin, theirs); k-- > 0;)
    if (theirs[k] != petSkin() && !mateIs(theirs[k]) && !(petOutThere() >> theirs[k] & 1)) c = theirs[k];
  const bool two = c >= 0;
  const int here = mateCount();
  Serial.printf("visit: %s%s%s\n", skinNick(g.skin), two ? " and " : "", two ? skinNick(c) : "");
  if (two || here) {  // three to five in a row: guests, the pet, the ones it lives with
    const bool left = side ? side < 0 : here ? mateX() > petX() : petX() > 160 - W / 2;
    const int n = 2 + two + here, gap = min(76, 256 / (n - 1)), first = 128 - gap * (n - 1) / 2;
    auto spot = [&](int k) { return left ? first + k * gap : 256 - first - k * gap; };  // from the door in
    if (two) {
      Guest &h = guests[1];
      h = Guest();
      h.on = true;
      h.skin = c;
      h.x = left ? -W - 48 : 368;
      walk(h, spot(0), now);
    }
    g.x = left ? -W - 4 : 324;
    walk(g, spot(two), now);
    petWalkTo(spot(two + 1), now);
    petHost(true);
    what = VISIT;
    step = 0;
    for (int k = 0; k < here; k++) mateStand(left ? k : here - 1 - k, spot(two + 2 + k), now);  // nearest first: nobody crosses
    return true;
  }
  int hostX = petX();
  const bool fromLeft = side ? side < 0 : hostX > 160 - W / 2;  // come in on the side with room
  if (side && (fromLeft ? hostX < 84 : hostX > 320 - W - 84)) petWalkTo(hostX = fromLeft ? 150 : 106, now);  // make room
  g.x = fromLeft ? -W - 4 : 324;
  walk(g, constrain(fromLeft ? hostX - 76 : hostX + 76, 0, 320 - W), now);
  petHost(true);
  what = VISIT;
  step = 0;
  return true;
}

void friendsVisit(uint32_t now) {
  if (skinCount() >= 2) comeIn(pickGuest(), 0, now);
}

bool friendsVisitFrom(int skin, int side, uint32_t now) { return skin != petSkin() && !mateIs(skin) && comeIn(skin, side, now); }

void friendsParty(uint32_t now, uint32_t ms, const char *const *ls, int n) {
  friendsHush();
  doorShut();
  lines = ls;
  nLines = n;
  lineIdx = 0;
  int slot = 0;
  static const int SLOTS[4] = {0, 64, 192, 256};  // the host takes the middle
  // Next to it, the ones it lives with: one takes the side it's on, two take both.
  const int here = mateCount();
  const unsigned taken = here == 2 ? 6 : here == 1 ? (mateX() < petX() ? 2 : 4) : 0;
  for (auto &g : guests) g.on = false;
  int order[64], cnt = 0;  // up to four of the others, picked at random: visitors and roommates
  const uint64_t pool = (petVisitSet() | petHomeSet()) & ~livesHere() & ~petNextDoor();
  for (int s = 0; s < skinCount() && s < 64; s++)
    if (pool >> s & 1) order[cnt++] = s;
  for (int i = cnt - 1; i > 0; i--) {
    const int j = random(i + 1), t = order[i];
    order[i] = order[j];
    order[j] = t;
  }
  for (int k = 0; k < cnt && slot < 4; k++) {
    if (taken >> slot & 1) {
      slot++;
      k--;
      continue;
    }
    Guest &g = guests[slot];
    g = Guest();
    g.on = true;
    g.skin = order[k];
    g.x = SLOTS[slot] < 128 ? -W - 4 - slot * 30 : 324 + (3 - slot) * 30;
    walk(g, SLOTS[slot], now);
    slot++;
  }
  petHost(true);
  petWalkTo(128, now);
  what = PARTY;
  step = 0;
  for (int k = 0, s = 0; k < here; k++, s++) {
    while (!(taken >> s & 1)) s++;
    mateStand(k, SLOTS[s], now);
  }
  endAt = ms ? now + ms : 0;
  nextConfetti = now + 2400;
}

void friendsEnd(uint32_t now) {
  if (what == PARTY && step < 2) {
    endAt = now;
    if (step == 0) {
      leaveAll(now);
      step = 3;
    }
  } else if (what == VISIT && step < 3) {
    step = 3;
    stepAt = now;
  }
}

bool friendsBusy() { return what != NOTHING; }

bool friendsHas(int skin) {
  for (auto &g : guests)
    if (g.on && g.skin == skin) return true;
  return false;
}

bool friendsTalking(uint32_t now) {
  for (auto &g : guests)
    if (g.on && g.say[0] && (int32_t)(now - g.sayFrom) >= 0 && (int32_t)(now - g.sayUntil) < 0) return true;
  return false;
}

void friendsHush() {
  for (auto &g : guests) g.sayUntil = g.sayFrom = 0;
}

bool friendsTap(int x, int y, uint32_t now) {
  for (auto &g : guests)
    if (g.on && !g.walking && x >= g.x + 8 && x < g.x + W - 8 && y >= 146 + TOP + 10) {
      play(g, ACT_HAPPY, 1, now);
      return true;
    }
  return false;
}

void friendsUpdate(uint32_t now) {
  static uint32_t last = 0;
  const float dt = last ? min(0.1f, (now - last) / 1000.0f) : 0;
  last = now;
  for (auto &g : guests) {
    if (!g.on) continue;
    if (g.walking) {
      const float step = 46 * dt * (g.target > g.x ? 1 : -1);
      g.x += step;
      if ((step > 0 && g.x >= g.target) || (step < 0 && g.x <= g.target)) {
        g.x = g.target;
        g.walking = false;
        if (g.leaving) {
          g.on = false;
          continue;
        }
        play(g, ACT_IDLE, 0, now);
      }
    }
    if ((int32_t)(now - g.frameAt) < 0) continue;  // a delayed start
    const uint16_t ms = skinMs(g.skin, g.act, g.frame);
    if (ms && now - g.frameAt >= ms) {
      g.frameAt = now;
      if (++g.frame >= skinFrames(g.skin, g.act)) {
        g.frame = 0;
        if (!g.walking && g.loops > 0 && --g.loops == 0) play(g, ACT_IDLE, 0, now);
      }
    }
  }
  if (what == VISIT) stepVisit(now);
  else if (what == PARTY) stepParty(now);
}

void friendsDraw(TFT_eSprite &band, uint32_t now) {
  const Canvas c{(uint16_t *)band.getPointer(), band.width(), band.height()};
  for (auto &g : guests) {
    if (!g.on) continue;
    const bool flip = g.faceLeft && g.act == ACT_WALK;
    const int px = (int)g.x;
    skinDraw(g.skin, g.act, g.frame, flip, c.p, c.w, c.h, px, TOP);
    const PetPoints p = skinPoints(g.skin, g.act, g.frame, flip);
    const PropId h = petHatProp(g.skin, g.act);
    if (h != PROP_COUNT) putProp(c, h, px + p.headX * PET_SCALE, TOP + p.headY * PET_SCALE, flip);
    if (g.act == ACT_DRINK) putProp(c, PROP_CAN, px + p.midX * PET_SCALE, TOP + p.midY * PET_SCALE);
    if (g.act == ACT_LOVE && (now / 500 + g.skin) % 3 == 0)
      drawHeartOutlined(c, px + W / 2 - 7 + (int)(now / 97 % 9) - 4, TOP + 10 - (int)(now / 40 % 20), 2, C_PINK);
  }
}

void friendsDrawBubbles(TFT_eSprite &band, uint32_t now) {
  if (petTalking(now)) return;  // one bubble at a time: the host goes first
  for (auto &g : guests) {
    if (!g.on || !g.say[0] || (int32_t)(now - g.sayFrom) < 0 || (int32_t)(now - g.sayUntil) >= 0) continue;
    const PetPoints p = skinPoints(g.skin, g.act, g.frame, false);
    drawBubble(band, g.say, (int)g.x + p.headX * PET_SCALE, TOP + p.headY * PET_SCALE);
  }
}
