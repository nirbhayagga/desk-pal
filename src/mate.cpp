#include "mate.h"

#include <Arduino.h>
#include "draw.h"
#include "friends.h"
#include "house.h"
#include "pet.h"
#include "scene.h"
#include "settings.h"
#include "defaults.h"
#include "sound.h"
#include "talk.h"

namespace {

enum Mode : uint8_t { IDLE, WALK, ONESHOT, PETTING, LOOK, SLEEP, GONE };  // GONE: out of sight, between two rooms

constexpr int W = 64, MIN_X = 4, MAX_X = 320 - W - 4, NEAR = 56, APART = 60, BED_LIFT = 8;

struct Mate {
  int skin = -1, withSkin = -1;  // who it is, and the pet it's here with
  Mode mode = IDLE;
  float x = 0, speed = 42;
  int target = 0, lookDir = -1, bedX = -1;
  bool faceLeft = false, leaving = false, toBed = false;
  bool meal = false;  // on its way to a meal with the pet, or at it (mateMeal)
  Act act = ACT_IDLE;
  int frame = 0, loops = 0;
  Act queue[2];
  int queued = 0;
  uint32_t frameAt = 0, idleUntil = 0, fxAt = 0, nameUntil = 0, wantedAt = 0, nextChat = 0;
  bool pressed = false;
  uint32_t pressStart = 0;
  char text[48] = "";
  uint32_t sayFrom = 0, sayUntil = 0;
};
Mate mates[MATE_MAX];
bool started = false;
uint32_t lastStep = 0;

// Something together, the pet and one of them: 0 walking over, 1 at it.
enum { M_NONE = -1, M_DRINK, M_PLAY, M_HUG, M_TALK, M_COUNT };
Mate *momentOf = nullptr;
int moment = M_NONE, momentStep = 0;
uint32_t momentAt = 0, nextMoment = 0;

bool past(uint32_t now, uint32_t t) { return (int32_t)(now - t) >= 0; }
bool here(const Mate &m) { return m.skin >= 0 && m.mode != GONE; }
bool around(const Mate &m) { return here(m) && !m.leaving; }
int goal(const Mate &m) { return m.mode == WALK ? m.target : (int)m.x; }  // where it is, or is walking to
Mate &other(Mate &m) { return mates[&m == mates ? 1 : 0]; }
bool talking(const Mate &m, uint32_t now) { return here(m) && m.text[0] && past(now, m.sayFrom) && !past(now, m.sayUntil); }

void say(Mate &m, const char *s, uint32_t now, uint32_t ms = 4500, uint32_t delay = 0) {
  if (m.skin < 0) return;
  snprintf(m.text, sizeof m.text, "%s", s);
  m.sayFrom = now + delay;
  m.sayUntil = m.sayFrom + ms;
}

void play(Mate &m, Act a, uint32_t now, uint32_t delay = 0) {
  if (!skinFrames(m.skin, a)) a = ACT_IDLE;
  if (a == ACT_GAME) m.faceLeft = true;
  m.act = a;
  m.frame = 0;
  m.frameAt = now + delay;
  m.lookDir = -1;
}

void toIdle(Mate &m, uint32_t now) {
  m.mode = IDLE;
  play(m, ACT_IDLE, now);
  m.idleUntil = now + random(2500, 7000);
}

void oneShot(Mate &m, Act a, uint32_t now, uint32_t delay = 0) {
  m.mode = ONESHOT;
  m.loops = petLoops(a);
  play(m, a, now, delay);
}

void next(Mate &m, uint32_t now) {
  if (m.queued) {
    const Act a = m.queue[0];
    m.queue[0] = m.queue[1];
    m.queued--;
    oneShot(m, a, now);
  } else if (m.toBed) {
    m.meal = false;
    m.toBed = false;
    m.mode = SLEEP;
    play(m, ACT_SLEEP, now);
  } else {
    m.meal = false;
    toIdle(m, now);
  }
}

void walkTo(Mate &m, int tx, uint32_t now) {
  m.target = m.leaving ? tx : constrain(tx, MIN_X, MAX_X);
  m.speed = 42;
  if (abs(m.target - (int)m.x) < 2) {
    m.x = m.target;
    next(m, now);
    return;
  }
  m.mode = WALK;
  m.faceLeft = m.target < m.x;
  play(m, ACT_WALK, now);
}

// Is that spot on the screen, and clear of the other one who lives here?
bool freeSpot(Mate &m, int tx) {
  if (tx < MIN_X || tx > MAX_X) return false;
  if (!petAway() && abs(petGoal() - tx) < 40) return false;  // not on top of the pet
  const Mate &o = other(m);
  return !around(o) || abs(goal(o) - tx) >= APART;
}

// Next to somebody at p: the closest spot with room, one step away or two.
int beside(Mate &m, int p, int gap = 70) {
  int best = -1;
  for (int k : {-1, 1, -2, 2}) {
    const int tx = p + k * gap;
    if (freeSpot(m, tx) && (best < 0 || abs(tx - m.x) < abs(best - m.x))) best = tx;
    if (k == 1 && best >= 0) break;  // two steps away only when there's no room closer
  }
  if (best >= 0) return best;
  for (int tx = MIN_X; tx <= MAX_X; tx += 4)  // none of those: the closest free spot anywhere, not on top of the other one
    if (abs(tx - p) >= gap && freeSpot(m, tx) && (best < 0 || abs(tx - m.x) < abs(best - m.x))) best = tx;
  return best >= 0 ? best : constrain(p + (p < 128 ? gap : -gap), MIN_X, MAX_X);
}

// A meal sends everyone to a spot around the middle, where the pet is headed. If the pet stopped
// somewhere else (she touched it on its way, or it came wandering back), that spot may be right
// where it stands: then this one takes its meal to a free spot next to it.
bool mealCrowded(Mate &m) {
  if (!petAway() && abs(petGoal() - (int)m.x) < NEAR) return true;
  const Mate &o = other(m);
  return &m != mates && around(o) && abs(goal(o) - (int)m.x) < APART - 12;
}

bool mealMove(Mate &m, uint32_t now) {  // true: it's walking to another spot, with what it was going to have
  const int tx = beside(m, petAway() ? goal(other(m)) : petGoal());
  if (!freeSpot(m, tx) || abs(tx - (int)m.x) < 2) return false;
  walkTo(m, tx, now);
  return true;
}

// Its bed: the pet's is the first, theirs are to the left of it, in the order they're listed.
int bedOf(const Mate &m) { return sceneBedX(&m == mates || !around(mates[0]) ? 1 : 2); }
int bedSpot(const Mate &m) { return constrain(m.bedX - W / 2, MIN_X, MAX_X); }
bool inBed(const Mate &m) { return m.bedX >= 0 && (m.mode == SLEEP || m.act == ACT_WAKE) && abs((int)m.x - bedSpot(m)) < 2; }

void drop(Mate &m) {  // whatever it was doing
  m.meal = false;
  m.queued = 0;
  m.toBed = false;
  m.pressed = false;
  m.lookDir = -1;
}

void endMoment() {
  if (moment != M_NONE && !friendsBusy()) petHost(false);
  moment = M_NONE;
  momentOf = nullptr;
}

void nobody(Mate &m) {
  if (momentOf == &m) endMoment();
  drop(m);
  m.skin = -1;
  m.leaving = false;
  m.sayFrom = m.sayUntil = 0;
}

// Who should be here now: the ones the pet lives with, unless they're out somewhere else. While the
// pet is out on the computer's desktop, the others keep the room.
int outWith = 0;  // how many of them go out on the computer's desktop with the pet

// The ones the pet lives with who aren't out somewhere else: first those out on the desktop with it,
// then those in the room.
int split(int there[MATE_MAX], int &nThere, int stay[MATE_MAX]) {
  int all[MATE_MAX], n = 0;
  nThere = 0;
  const int cnt = petMates(petSkin(), all);
  for (int k = 0; k < cnt; k++) {
    if (petOutThere() >> all[k] & 1) continue;
    if (house::palIsOut() && nThere < outWith) there[nThere++] = all[k];
    else if (!friendsHas(all[k])) stay[n++] = all[k];
  }
  return n;
}

int wanted(int out[MATE_MAX]) {
  if (petAway() && !house::palIsOut()) return 0;
  int there[MATE_MAX], nThere;
  return split(there, nThere, out);
}

// Who each of the two should be: the one it is, if that one still belongs here; the pet it just
// traded places with; or one that isn't here yet. -1: nobody.
void assign(int want[MATE_MAX]) {
  int list[MATE_MAX];
  const int n = wanted(list);
  bool used[MATE_MAX] = {};
  for (int i = 0; i < MATE_MAX; i++) want[i] = -1;
  for (int i = 0; i < MATE_MAX; i++)
    for (int k = 0; k < n; k++)
      if (!used[k] && mates[i].skin == list[k]) want[i] = list[k], used[k] = true;
  for (int i = 0; i < MATE_MAX; i++)  // she switched to this one: it becomes the one that was out
    for (int k = 0; k < n; k++)
      if (want[i] < 0 && !used[k] && mates[i].skin >= 0 && mates[i].skin == petSkin() && mates[i].withSkin == list[k])
        want[i] = list[k], used[k] = true;
  for (int pass = 0; pass < 2; pass++)  // the rest: first whoever is here as somebody else, then the free places
    for (int i = 0; i < MATE_MAX; i++)
      for (int k = 0; k < n; k++)
        if (want[i] < 0 && !used[k] && (mates[i].skin >= 0) == (pass == 0)) want[i] = list[k], used[k] = true;
}

void comeAs(Mate &m, int s, uint32_t now) {
  drop(m);
  if (s != m.skin) m.nameUntil = now + 2500;
  m.skin = s;
  m.withSkin = petSkin();
  m.leaving = false;
  m.nextChat = now + random(3, 8) * 60000UL;
  nextMoment = now + random(90, 240) * 1000UL;
}

void comeIn(Mate &m, int s, int side, uint32_t now) {
  if (momentOf == &m) endMoment();
  comeAs(m, s, now);
  const int p = petGoal();
  const bool left = side ? side < 0 : petX() < 160;
  const bool second = around(other(m));  // behind the other one, and to a spot of its own
  m.x = left ? -W - 44 - second * 70 : 320 + 44 + second * 70;  // a little behind
  int tx = -1;
  for (int k : {1, -1, 2, -2}) {
    const int c = p + (left ? -k : k) * 70;
    if (freeSpot(m, c)) {
      tx = c;
      break;
    }
  }
  walkTo(m, tx >= 0 ? tx : beside(m, p), now);
}

// With one pal each, it may be on its way between two boards: nobody new comes in until that's settled.
bool onePalEach() { return house::linked() && cfg.housePals == house::PALS_EACH; }

void startMoment(Mate &m, int what, uint32_t now) {
  moment = what;
  momentOf = &m;
  momentStep = 0;
  momentAt = now;
  petHost(true);
  const int tx = beside(m, petGoal(), what == M_HUG ? 46 : 64);  // where the pet stops, if it's still walking
  walkTo(m, tx, now);
  Mate &o = other(m);  // the third one makes room
  if (around(o) && o.mode != SLEEP && o.mode != PETTING && abs(goal(o) - m.target) < APART) {
    drop(o);
    walkTo(o, beside(o, m.target), now);
  }
}

void stepMoment(uint32_t now) {
  Mate &m = *momentOf;
  if (friendsBusy() || petAway() || petLeaving() || m.leaving || petSleepTime(now)) return endMoment();
  if (momentStep == 0) {
    if (m.mode == WALK && now - momentAt < 9000) return;
    const char *a = nullptr, *b = nullptr;
    bool meFirst = true;
    switch (moment) {
      case M_DRINK: a = "Want a " SODA "?", b = "Always!"; petAct(ACT_DRINK, now); break;
      case M_PLAY: a = "Let's play!", b = "Yay!"; petAct(ACT_PARTY, now); break;
      case M_HUG: a = "Hug?", b = "Hug!"; petAct(ACT_LOVE, now); break;
      default:  // their own talk, if these two have one; else what any friends say
        meFirst = random(2);
        if (random(100) >= 75 || !(skinTalk(meFirst ? m.skin : petSkin(), meFirst ? petSkin() : m.skin, a, b) ||
                                   (meFirst = !meFirst, skinTalk(meFirst ? m.skin : petSkin(), meFirst ? petSkin() : m.skin, a, b))))
          talkPair(a, b);
        petAct(ACT_PETTED, now);
    }
    if (cfg.talk) {
      if (meFirst) say(m, a, now, 3200), petSay(b, now, 3200, 3400);
      else petSay(a, now, 3200), say(m, b, now, 3200, 3400);
    }
    Mate &o = other(m);  // the third one is in on it too, and has the last word
    if (around(o) && (o.mode == IDLE || o.mode == WALK) && !o.pressed) {
      static const char *const AFTER[] = {"Ha!", "Same!", "Aww.", "So true!", "Hehe."};
      const char *last = moment == M_DRINK ? "Me too!" : moment == M_PLAY ? "Wait for me!" : moment == M_HUG ? "Group hug!" : AFTER[random(5)];
      drop(o);
      if (moment == M_HUG) {  // over to the pet's other side
        const int side = m.target < petX() ? 46 : -46;
        o.queued = 1;
        o.queue[0] = ACT_LOVE;
        walkTo(o, petX() + side, now);
      } else {
        oneShot(o, moment == M_DRINK ? ACT_DRINK : moment == M_PLAY ? ACT_PARTY : ACT_HAPPY, now, moment == M_TALK ? 6600 : random(300, 700));
      }
      if (cfg.talk) say(o, last, now, 2400, moment == M_HUG ? 2200 : 6800);
    }
    momentStep = 1;
    momentAt = now + (around(other(m)) ? 9400 : 7500);
    return;
  }
  if (past(now, momentAt)) endMoment();
}

void idle(Mate &m, uint32_t now) {
  if (petSleepTime(now)) {
    if (m.bedX >= 0 && abs((int)m.x - bedSpot(m)) >= 2) {
      m.toBed = true;
      walkTo(m, bedSpot(m), now);
    } else if (m.bedX < 0 && ((!petAway() && abs(petGoal() - (int)m.x) < NEAR) || !freeSpot(m, (int)m.x))) {  // no bed here: not on top of the others
      m.toBed = true;
      walkTo(m, beside(m, petAway() ? goal(other(m)) : petGoal()), now);
    } else {
      m.mode = SLEEP;
      play(m, ACT_SLEEP, now);
    }
    return;
  }
  if (friendsBusy() || momentOf == &m) return;
  const int p = petGoal();  // where the pet is, or is going; far off when it's out
  if (abs(p - (int)m.x) < (sceneGameX() < 0 ? NEAR : 40)) {  // out of its way
    walkTo(m, beside(m, p), now);
    return;
  }
  Mate &o = other(m);
  if (&m != mates && around(o) && abs(goal(o) - (int)m.x) < APART - 12) {  // and not on top of the other one
    walkTo(m, beside(m, goal(o)), now);
    return;
  }
  if (!past(now, m.idleUntil)) return;
  const int roll = random(100);
  const bool gameTaken = around(o) && (o.act == ACT_GAME || (o.queued && o.queue[0] == ACT_GAME));  // one second player
  if (petIsCold() && roll < 20) {
    oneShot(m, ACT_SHIVER, now);
  } else if (sceneGameX() >= 0 && roll < 60 && !gameTaken && skinFrames(m.skin, ACT_GAME)) {  // the second player
    m.queued = 1;
    m.queue[0] = ACT_GAME;
    walkTo(m, sceneGameX() + 12, now);
  } else if (roll < 65) {
    const int tx = random(MIN_X, MAX_X + 1);
    if (abs(tx - (int)m.x) > 30 && abs(tx - p) >= NEAR + 8 && freeSpot(m, tx)) walkTo(m, tx, now);
    else m.idleUntil = now + random(1500, 4000);
  } else if (roll < 72) {
    oneShot(m, ACT_WAVE, now);
  } else if (roll < 78) {
    oneShot(m, ACT_PETTED, now);
  } else {
    m.idleUntil = now + random(3000, 6000);
  }
}

void chatter(Mate &m, uint32_t now) {
  if (!cfg.talk || !past(now, m.nextChat)) return;
  if (m.mode == SLEEP || friendsBusy() || moment != M_NONE || petTalking(now) || talking(other(m), now)) return;
  m.nextChat = now + random(5 * 60000, 11 * 60000);
  const int n = skinLines(m.skin);
  say(m, n && random(100) < 60 ? skinLine(m.skin, random(n)) : talkLine(TK_RANDOM), now);
}

void leave(Mate &m, bool right, uint32_t now) {
  if (!here(m)) return;
  if (momentOf == &m) endMoment();
  drop(m);
  m.leaving = true;
  walkTo(m, right ? 322 : -W - 2, now);
  const float mine = fabsf(m.target - m.x), its = right ? 322 - petX() : petX() + W + 2;
  m.speed = constrain(mine / (its / 42 + 0.8f), 42.0f, 80.0f);  // together, or just behind
}

// The k-th one that's around, left to right.
Mate *nth(int k) {
  Mate *a = around(mates[0]) ? &mates[0] : nullptr, *b = around(mates[1]) ? &mates[1] : nullptr;
  if (a && b && b->x < a->x) {
    Mate *t = a;
    a = b;
    b = t;
  }
  if (!a) a = b, b = nullptr;
  return k == 0 ? a : k == 1 ? b : nullptr;
}

// Whose it is: the one under the point, if it's closer to it than to the pet and the other one.
Mate *at(int sx, int sy) {
  const int top = 146 + PET_FOOT_Y - skinH();
  if (sy < top || sy >= top + skinH()) return nullptr;
  Mate *best = nullptr;
  for (Mate &m : mates) {
    if (!around(m) || sx < m.x || sx >= m.x + W) continue;
    if (!best || fabsf(sx - (m.x + W / 2)) < fabsf(sx - (best->x + W / 2))) best = &m;
  }
  if (best && !petAway() && fabsf(sx - (best->x + W / 2)) >= abs(sx - (petX() + W / 2))) return nullptr;
  return best;
}

void update(Mate &m, int want, uint32_t now, float dt) {
  // Who's here?
  if (want < 0) m.wantedAt = 0;
  else if (!m.wantedAt) m.wantedAt = now | 1;
  if (m.skin >= 0 && m.skin == petSkin() && want >= 0 && want == m.withSkin && !petAway()) {  // she switched to this one: they trade places
    const int mine = (int)m.x;
    m.x = petX();
    petPlace(mine);
    comeAs(m, want, now);
    toIdle(m, now);
  } else if (m.skin >= 0 && (m.skin == petSkin() || friendsHas(m.skin))) {
    nobody(m);  // never two of it
  } else if (m.skin >= 0 && want >= 0 && m.skin != want && !m.leaving) {  // another pet, with others of its own
    if (momentOf == &m) endMoment();
    comeAs(m, want, now);
    oneShot(m, ACT_WAVE, now);
  } else if (m.skin >= 0 && want < 0 && !m.leaving) {
    if (petAway() || !petLeaving()) leave(m, petAway() ? m.x >= 128 : petX() < m.x, now);
  } else if (m.skin < 0 && want >= 0 && !petLeaving()) {
    if (!started) {
      comeAs(m, want, now);
      m.x = beside(m, petX());
      toIdle(m, now);
    } else if (past(now, m.wantedAt + (onePalEach() ? 6000 : 300)) && !friendsBusy()) {
      comeIn(m, want, 0, now);
    }
  }
  if (m.skin < 0) return;
  if (want == m.skin) m.withSkin = petSkin();
  if (m.leaving && want == m.skin && !petLeaving()) {  // it isn't going after all
    m.leaving = false;
    m.mode = IDLE;
    walkTo(m, beside(m, petGoal()), now);
  }
  if (m.bedX != bedOf(m)) {
    m.bedX = bedOf(m);
    m.toBed = false;
    if (m.mode == SLEEP) toIdle(m, now);
  }

  if (m.lookDir < 0 && past(now, m.frameAt)) {
    const uint16_t ms = skinMs(m.skin, m.act, m.frame);
    if (ms && now - m.frameAt >= ms) {
      m.frameAt = now;
      if (++m.frame >= skinFrames(m.skin, m.act)) {
        m.frame = 0;
        if (m.mode == ONESHOT && --m.loops <= 0) next(m, now);
      }
    }
  }
  switch (m.mode) {
    case IDLE:
      if (!m.leaving) idle(m, now);
      break;
    case WALK: {
      const float step = m.speed * dt * (m.target > m.x ? 1 : -1);
      m.x += step;
      if ((step > 0 && m.x >= m.target) || (step < 0 && m.x <= m.target)) {
        m.x = m.target;
        if (!m.leaving) {
          if (m.meal && m.queued && mealCrowded(m) && mealMove(m, now)) break;  // the pet is standing in its spot
          next(m, now);
        } else if (want < 0) {
          nobody(m);
          return;
        } else {
          m.mode = GONE;
        }
      }
      break;
    }
    case ONESHOT:  // eating, and the pet came to stand right here: over a bit, and it starts again
      if (m.meal && m.queued == 1 && mealCrowded(m)) {
        const Act having = m.act;
        m.queue[1] = m.queue[0];
        m.queue[0] = having;
        m.queued = 2;
        if (!mealMove(m, now)) m.queue[0] = m.queue[1], m.queued = 1;
      }
      break;
    case SLEEP:
      if (!petSleepTime(now)) {
        oneShot(m, ACT_WAKE, now);
      } else if (past(now, m.fxAt)) {
        petZAt((int)m.x, inBed(m) ? BED_LIFT : 0, now);
        m.fxAt = now + 1400;
      }
      break;
    case GONE:
      if (want < 0) {
        nobody(m);
        return;
      }
      break;
    default: break;
  }
  if (m.act == ACT_LOVE && m.mode == ONESHOT && past(now, m.fxAt)) {
    petHeartAt((int)m.x, now);
    m.fxAt = now + 700;
  }
  if (m.leaving || m.mode == GONE) return;
  chatter(m, now);
}

}  // namespace

void mateSetOut(int n) { outWith = constrain(n, 0, MATE_MAX); }
int mateOutList(int out[MATE_MAX]) {
  int stay[MATE_MAX], n;
  split(out, n, stay);
  return n;
}

int mateCount() { return around(mates[0]) + around(mates[1]); }
int mateSkin(int k) { return nth(k) ? nth(k)->skin : -1; }
int mateX(int k) { return nth(k) ? (int)nth(k)->x : -1000; }
bool mateIs(int skin) { return skin >= 0 && ((mates[0].skin == skin) || (mates[1].skin == skin)); }
bool mateTalking(uint32_t now) { return talking(mates[0], now) || talking(mates[1], now); }
void mateHush() {
  for (Mate &m : mates) m.sayFrom = m.sayUntil = 0;
}

void mateSay(const char *s, uint32_t now, uint32_t ms, uint32_t delay) {
  for (Mate &m : mates)
    if (here(m)) return say(m, s, now, ms, delay);
}

int mateMiddle() {
  const int n = mateCount();
  if (n != 1) return 128;  // by itself, or between the two
  return petX() <= nth(0)->x ? 92 : 164;
}

void mateJoin(Act a, uint32_t now) {
  for (Mate &m : mates) {
    if (!around(m) || m.mode == PETTING) continue;
    drop(m);
    oneShot(m, a, now, random(120, 450));
  }
}

void mateMeal(Act first, Act after, uint32_t now) {
  const int n = mateCount(), middle = mateMiddle();
  if (!n) return;
  endMoment();
  for (int k = 0; k < n; k++) {
    Mate &m = *nth(k);
    drop(m);
    m.meal = true;
    m.queued = 2;
    m.queue[0] = first;
    m.queue[1] = after;
    m.target = -1000;  // so the two don't count each other's old spots as taken
  }
  if (n == 1) return walkTo(*nth(0), middle == 92 ? 164 : 92, now);
  Mate *l = nth(0), *r = nth(1);  // nth() goes by where they stand, and walkTo moves nobody yet
  walkTo(*l, 52, now);
  walkTo(*r, 204, now);
}

void mateStand(int k, int tx, uint32_t now) {
  Mate *m = nth(k);
  if (!m) return;
  if (momentOf) moment = M_NONE, momentOf = nullptr;  // the friends have the pet now
  drop(*m);
  walkTo(*m, tx, now);
}

void mateTogether(int what, uint32_t now) {
  const int n = mateCount();
  if (!n || moment != M_NONE || friendsBusy() || petAway()) return;
  Mate &m = *nth(random(n));
  drop(m);
  startMoment(m, what >= 0 && what < M_COUNT ? what : (int)random(M_COUNT), now);
}

void mateEnter(int side, bool back, uint32_t now) {
  int want[MATE_MAX];
  assign(want);
  for (int i = 0; i < MATE_MAX; i++) {
    Mate &m = mates[i];
    const int s = want[i];
    if (s < 0 || (back && here(m) && s == m.skin && !m.leaving)) continue;
    if (m.skin < 0 && !back && onePalEach()) continue;  // it may be on its way home: mateUpdate waits for that
    comeIn(m, s, side, now);
  }
}

void mateLeave(bool right, uint32_t now) {
  for (Mate &m : mates) leave(m, right, now);
}

bool mateOffstage() {
  for (const Mate &m : mates)
    if (here(m) && !(m.leaving && (m.x <= -W || m.x >= 320))) return false;
  return true;
}

bool mateAt(int sx, int sy) { return at(sx, sy) != nullptr; }

bool mateTouch(bool down, int sx, int sy, uint32_t now) {
  static bool elsewhere = false;  // this finger came down somewhere else
  Mate *held = mates[0].pressed ? &mates[0] : mates[1].pressed ? &mates[1] : nullptr;
  if (down && !held && !elsewhere) {
    if (Mate *m = at(sx, sy)) {
      held = m;
      m->pressed = true;
      m->pressStart = now;
      m->queued = 0;
      m->toBed = false;
      if (momentOf == m) endMoment();
      petStir(now);
    } else {
      elsewhere = true;
    }
  }
  if (!down) elsewhere = false;
  if (held && down) {
    Mate &m = *held;
    if (m.mode != PETTING) {
      m.mode = PETTING;
      play(m, ACT_PETTED, now);
    }
    if (past(now, m.fxAt)) {
      petHeartAt((int)m.x, now);
      m.fxAt = now + 350;
    }
    return true;
  }
  if (held) {  // let go
    Mate &m = *held;
    m.pressed = false;
    const bool tap = now - m.pressStart < 350;
    oneShot(m, tap ? ACT_HAPPY : ACT_LOVE, now);
    sound::play(sound::CHIRP, 0.7f + skinId(m.skin) % 64 / 80.0f);
    if (tap)
      for (int i = 0; i < 3; i++) petHeartAt((int)m.x, now);
    return true;
  }
  for (Mate &m : mates) {  // they watch the finger too
    if (!around(m) || momentOf == &m) continue;
    if (down && (m.mode == IDLE || m.mode == LOOK)) {
      m.mode = LOOK;
      m.lookDir = petDirFrom((int)m.x, sx, sy);
    } else if (!down && m.mode == LOOK) {
      toIdle(m, now);
    }
  }
  return false;
}

void mateUpdate(uint32_t now) {
  const float dt = lastStep ? min(0.2f, (now - lastStep) / 1000.0f) : 0;
  lastStep = now;
  int want[MATE_MAX];
  assign(want);
  for (int i = 0; i < MATE_MAX; i++) update(mates[i], want[i], now, dt);
  started = true;
  if (moment != M_NONE) {
    if (!momentOf || !around(*momentOf)) endMoment();
    else stepMoment(now);
  } else if (past(now, nextMoment) && mateCount()) {
    Mate &m = *nth(random(mateCount()));
    if (m.mode == IDLE && petIsFree(now) && !friendsBusy() && !petSleepTime(now) && sceneGameX() < 0 && !petTalking(now)) {
      nextMoment = now + random(6, 14) * 60000UL;
      startMoment(m, random(100) < 45 ? M_TALK : (int)random(M_TALK), now);
    } else {
      nextMoment = now + 5000;
    }
  }
}

void mateDraw(TFT_eSprite &band, uint32_t now) {
  for (Mate &m : mates) {
    if (!here(m)) continue;
    PalLook l;
    l.skin = m.skin;
    l.act = m.mode == LOOK ? ACT_LOOK : m.act;
    l.frame = m.mode == LOOK ? skinLookFrame(m.lookDir) : m.frame;
    l.flip = m.faceLeft && l.act == ACT_WALK;
    l.bedX = inBed(m) ? m.bedX : -1;
    l.x = (int)m.x;
    l.y = PET_FOOT_Y - skinH() - (inBed(m) ? BED_LIFT : 0);
    l.fxAt = &m.fxAt;
    petDrawPal(band, l, now);
  }
}

void mateDrawBubble(TFT_eSprite &band, uint32_t now) {
  if (petTalking(now) || friendsTalking(now)) return;
  for (Mate &m : mates) {
    if (!here(m)) continue;
    const bool looking = m.mode == LOOK;
    const PetPoints p = skinPoints(m.skin, looking ? ACT_LOOK : m.act, looking ? skinLookFrame(m.lookDir) : m.frame, m.faceLeft && m.act == ACT_WALK);
    const int headX = (int)m.x + p.headX * PET_SCALE, headY = PET_FOOT_Y - skinH() - (inBed(m) ? BED_LIFT : 0) + p.headY * PET_SCALE;
    if (talking(m, now)) drawBubble(band, m.text, headX, headY);
    else if (!past(now, m.nameUntil) || petOutfit(m.skin).tag == TAG_ALWAYS) petDrawName(band, m.skin, headX, headY);
  }
}
