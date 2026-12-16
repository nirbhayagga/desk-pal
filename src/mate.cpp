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

constexpr int W = 64, MIN_X = 4, MAX_X = 320 - W - 4, NEAR = 56, BED_LIFT = 8;

int skin = -1, withSkin = -1;  // who it is, and the pet it's here with
Mode mode = IDLE;
float x = 0, speed = 42;
int target = 0, lookDir = -1, bedX = -1;
bool faceLeft = false, leaving = false, toBed = false, started = false;
Act act = ACT_IDLE;
int frame = 0, loops = 0;
Act queue[2];
int queued = 0;
uint32_t frameAt = 0, idleUntil = 0, fxAt = 0, nameUntil = 0, wantedAt = 0, nextChat = 0, lastStep = 0;
bool pressed = false;
uint32_t pressStart = 0;
char text[48] = "";
uint32_t sayFrom = 0, sayUntil = 0;

// Something together: 0 walking over, 1 at it.
enum { M_NONE = -1, M_DRINK, M_PLAY, M_HUG, M_TALK, M_COUNT };
int moment = M_NONE, momentStep = 0;
uint32_t momentAt = 0, nextMoment = 0;

bool past(uint32_t now, uint32_t t) { return (int32_t)(now - t) >= 0; }
bool here() { return skin >= 0 && mode != GONE; }

void play(Act a, uint32_t now, uint32_t delay = 0) {
  if (!skinFrames(skin, a)) a = ACT_IDLE;
  if (a == ACT_GAME) faceLeft = true;
  act = a;
  frame = 0;
  frameAt = now + delay;
  lookDir = -1;
}

void toIdle(uint32_t now) {
  mode = IDLE;
  play(ACT_IDLE, now);
  idleUntil = now + random(2500, 7000);
}

void oneShot(Act a, uint32_t now, uint32_t delay = 0) {
  mode = ONESHOT;
  loops = petLoops(a);
  play(a, now, delay);
}

void next(uint32_t now) {
  if (queued) {
    const Act a = queue[0];
    queue[0] = queue[1];
    queued--;
    oneShot(a, now);
  } else if (toBed) {
    toBed = false;
    mode = SLEEP;
    play(ACT_SLEEP, now);
  } else {
    toIdle(now);
  }
}

void walkTo(int tx, uint32_t now) {
  target = leaving ? tx : constrain(tx, MIN_X, MAX_X);
  speed = 42;
  if (abs(target - (int)x) < 2) {
    x = target;
    next(now);
    return;
  }
  mode = WALK;
  faceLeft = target < x;
  play(ACT_WALK, now);
}

// Next to somebody at p, on the side with room that's closer.
int beside(int p, int gap = 70) {
  const int l = p - gap, r = p + gap;
  if (l < MIN_X) return min(r, MAX_X);
  if (r > MAX_X) return l;
  return abs(l - x) <= abs(r - x) ? l : r;
}

int bedSpot() { return constrain(bedX - W / 2, MIN_X, MAX_X); }
bool inBed() { return bedX >= 0 && (mode == SLEEP || act == ACT_WAKE) && abs((int)x - bedSpot()) < 2; }

void drop() {  // whatever it was doing
  queued = 0;
  toBed = false;
  pressed = false;
  lookDir = -1;
}

void endMoment() {
  if (moment != M_NONE && !friendsBusy()) petHost(false);
  moment = M_NONE;
}

void nobody() {
  endMoment();
  drop();
  skin = -1;
  leaving = false;
  mateHush();
}

// Who should be here now: the one the pet lives with, unless it's out somewhere else. While the pet
// is out on the computer's desktop, the other one keeps the room.
int wanted() {
  if (petAway() && !house::palIsOut()) return -1;
  const int m = petMate(petSkin());
  return m < 0 || (petOutThere() >> m & 1) || friendsHas(m) ? -1 : m;
}

void comeAs(int s, uint32_t now) {
  drop();
  if (s != skin) nameUntil = now + 2500;
  skin = s;
  withSkin = petSkin();
  leaving = false;
  nextChat = now + random(3, 8) * 60000UL;
  nextMoment = now + random(90, 240) * 1000UL;
}

void comeIn(int s, int side, uint32_t now) {
  endMoment();
  comeAs(s, now);
  const int p = petGoal();
  const bool left = side ? side < 0 : petX() < 160;
  x = left ? -W - 44 : 320 + 44;  // a little behind
  walkTo(left ? (p - 70 >= MIN_X ? p - 70 : p + 70) : (p + 70 <= MAX_X ? p + 70 : p - 70), now);
}

// With one pal each, it may be on its way between two boards: nobody new comes in until that's settled.
bool onePalEach() { return house::linked() && cfg.housePals == house::PALS_EACH; }

void startMoment(int what, uint32_t now) {
  moment = what;
  momentStep = 0;
  momentAt = now;
  petHost(true);
  walkTo(beside(petX(), what == M_HUG ? 46 : 64), now);
}

void stepMoment(uint32_t now) {
  if (friendsBusy() || petAway() || petLeaving() || leaving || petSleepTime(now)) return endMoment();
  if (momentStep == 0) {
    if (mode == WALK && now - momentAt < 9000) return;
    const char *a = nullptr, *b = nullptr;
    bool meFirst = true;
    switch (moment) {
      case M_DRINK: a = "Want a " SODA "?", b = "Always!"; petAct(ACT_DRINK, now); break;
      case M_PLAY: a = "Let's play!", b = "Yay!"; petAct(ACT_PARTY, now); break;
      case M_HUG: a = "Hug?", b = "Hug!"; petAct(ACT_LOVE, now); break;
      default:  // their own talk, if these two have one; else what any friends say
        meFirst = random(2);
        if (random(100) >= 75 || !(skinTalk(meFirst ? skin : petSkin(), meFirst ? petSkin() : skin, a, b) ||
                                   (meFirst = !meFirst, skinTalk(meFirst ? skin : petSkin(), meFirst ? petSkin() : skin, a, b))))
          talkPair(a, b);
        petAct(ACT_PETTED, now);
    }
    if (cfg.talk) {
      if (meFirst) mateSay(a, now, 3200), petSay(b, now, 3200, 3400);
      else petSay(a, now, 3200), mateSay(b, now, 3200, 3400);
    }
    momentStep = 1;
    momentAt = now + 7500;
    return;
  }
  if (past(now, momentAt)) endMoment();
}

void idle(uint32_t now) {
  if (petSleepTime(now)) {
    if (bedX >= 0 && abs((int)x - bedSpot()) >= 2) {
      toBed = true;
      walkTo(bedSpot(), now);
    } else if (bedX < 0 && !petAway() && abs(petGoal() - (int)x) < NEAR) {  // no bed here: not on top of the other one
      toBed = true;
      walkTo(beside(petGoal()), now);
    } else {
      mode = SLEEP;
      play(ACT_SLEEP, now);
    }
    return;
  }
  if (friendsBusy() || moment != M_NONE) return;
  const int p = petGoal();  // where the pet is, or is going; far off when it's out
  if (abs(p - (int)x) < (sceneGameX() < 0 ? NEAR : 40)) {  // out of its way
    walkTo(beside(p), now);
    return;
  }
  if (!past(now, idleUntil)) return;
  const int roll = random(100);
  if (petIsCold() && roll < 20) {
    oneShot(ACT_SHIVER, now);
  } else if (sceneGameX() >= 0 && roll < 60 && skinFrames(skin, ACT_GAME)) {  // the second player
    queued = 1;
    queue[0] = ACT_GAME;
    walkTo(sceneGameX() + 12, now);
  } else if (roll < 65) {
    const int tx = random(MIN_X, MAX_X + 1);
    if (abs(tx - (int)x) > 30 && abs(tx - p) >= NEAR + 8) walkTo(tx, now);
    else idleUntil = now + random(1500, 4000);
  } else if (roll < 72) {
    oneShot(ACT_WAVE, now);
  } else if (roll < 78) {
    oneShot(ACT_PETTED, now);
  } else {
    idleUntil = now + random(3000, 6000);
  }
}

void chatter(uint32_t now) {
  if (!cfg.talk || !past(now, nextChat)) return;
  if (mode == SLEEP || friendsBusy() || moment != M_NONE || petTalking(now)) return;
  nextChat = now + random(5 * 60000, 11 * 60000);
  const int n = skinLines(skin);
  mateSay(n && random(100) < 60 ? skinLine(skin, random(n)) : talkLine(TK_RANDOM), now);
}

}  // namespace

int mateSkin() { return skin; }
int mateX() { return here() ? (int)x : -1000; }
bool mateTalking(uint32_t now) { return here() && text[0] && past(now, sayFrom) && !past(now, sayUntil); }
void mateHush() { sayFrom = sayUntil = 0; }

void mateSay(const char *s, uint32_t now, uint32_t ms, uint32_t delay) {
  if (skin < 0) return;
  snprintf(text, sizeof text, "%s", s);
  sayFrom = now + delay;
  sayUntil = sayFrom + ms;
}

int mateMiddle() {
  if (!here() || leaving) return 128;
  return petX() <= x ? 92 : 164;
}

void mateJoin(Act a, uint32_t now) {
  if (!here() || leaving || mode == PETTING) return;
  drop();
  oneShot(a, now, random(120, 450));
}

void mateMeal(Act first, Act after, uint32_t now) {
  if (!here() || leaving) return;
  endMoment();
  drop();
  const int tx = mateMiddle() == 92 ? 164 : 92;
  queued = 2;
  queue[0] = first;
  queue[1] = after;
  walkTo(tx, now);
}

void mateStand(int tx, uint32_t now) {
  if (!here() || leaving) return;
  moment = M_NONE;  // the friends have the pet now
  drop();
  walkTo(tx, now);
}

void mateTogether(int what, uint32_t now) {
  if (!here() || leaving || moment != M_NONE || friendsBusy() || petAway()) return;
  drop();
  startMoment(what >= 0 && what < M_COUNT ? what : (int)random(M_COUNT), now);
}

void mateEnter(int side, bool back, uint32_t now) {
  const int s = wanted();
  if (s < 0 || (back && here() && s == skin && !leaving)) return;
  if (skin < 0 && !back && onePalEach()) return;  // it may be on its way home: mateUpdate waits for that
  comeIn(s, side, now);
}

void mateLeave(bool right, uint32_t now) {
  if (!here()) return;
  endMoment();
  drop();
  leaving = true;
  walkTo(right ? 322 : -W - 2, now);
  const float mine = fabsf(target - x), its = right ? 322 - petX() : petX() + W + 2;
  speed = constrain(mine / (its / 42 + 0.8f), 42.0f, 80.0f);  // together, or just behind
}

bool mateOffstage() { return !here() || (leaving && (x <= -W || x >= 320)); }

bool mateAt(int sx, int sy) {
  const int top = 146 + PET_FOOT_Y - skinH();
  if (!here() || leaving || sx < x || sx >= x + W || sy < top || sy >= top + skinH()) return false;
  return petAway() || fabsf(sx - (x + W / 2)) < abs(sx - (petX() + W / 2));
}

bool mateTouch(bool down, int sx, int sy, uint32_t now) {
  static bool other = false;  // this finger came down somewhere else
  if (down && !pressed && !other) {
    if (mateAt(sx, sy)) {
      pressed = true;
      pressStart = now;
      queued = 0;
      toBed = false;
      if (moment != M_NONE) endMoment();
      petStir(now);
    } else {
      other = true;
    }
  }
  if (!down) other = false;
  if (pressed && down) {
    if (mode != PETTING) {
      mode = PETTING;
      play(ACT_PETTED, now);
    }
    if (past(now, fxAt)) {
      petHeartAt((int)x, now);
      fxAt = now + 350;
    }
    return true;
  }
  if (pressed) {  // let go
    pressed = false;
    const bool tap = now - pressStart < 350;
    oneShot(tap ? ACT_HAPPY : ACT_LOVE, now);
    sound::play(sound::CHIRP, 0.7f + skinId(skin) % 64 / 80.0f);
    if (tap)
      for (int i = 0; i < 3; i++) petHeartAt((int)x, now);
    return true;
  }
  if (here() && !leaving && moment == M_NONE) {  // it watches the finger too
    if (down && (mode == IDLE || mode == LOOK)) {
      mode = LOOK;
      lookDir = petDirFrom((int)x, sx, sy);
    } else if (!down && mode == LOOK) {
      toIdle(now);
    }
  }
  return false;
}

void mateUpdate(uint32_t now) {
  const float dt = lastStep ? min(0.2f, (now - lastStep) / 1000.0f) : 0;
  lastStep = now;

  // Who's here?
  const int want = wanted();
  if (want < 0) wantedAt = 0;
  else if (!wantedAt) wantedAt = now | 1;
  if (skin >= 0 && skin == petSkin() && want == withSkin && !petAway()) {  // she switched to this one: they trade places
    const int mine = (int)x;
    x = petX();
    petPlace(mine);
    comeAs(want, now);
    toIdle(now);
  } else if (skin >= 0 && (skin == petSkin() || friendsHas(skin))) {
    nobody();  // never two of it
  } else if (skin >= 0 && want >= 0 && skin != want && !leaving) {  // another pet, with a partner of its own
    endMoment();
    comeAs(want, now);
    oneShot(ACT_WAVE, now);
  } else if (skin >= 0 && want < 0 && !leaving) {
    if (petAway() || !petLeaving()) mateLeave(petAway() ? x >= 128 : petX() < x, now);
  } else if (skin < 0 && want >= 0 && !petLeaving()) {
    if (!started) {
      comeAs(want, now);
      x = beside(petX());
      toIdle(now);
    } else if (past(now, wantedAt + (onePalEach() ? 6000 : 300)) && !friendsBusy()) {
      comeIn(want, 0, now);
    }
  }
  started = true;
  if (skin < 0) return;
  if (want == skin) withSkin = petSkin();
  if (leaving && want == skin && !petLeaving()) {  // it isn't going after all
    leaving = false;
    mode = IDLE;
    walkTo(beside(petGoal()), now);
  }
  if (bedX != sceneBedX(1)) {
    bedX = sceneBedX(1);
    toBed = false;
    if (mode == SLEEP) toIdle(now);
  }

  if (lookDir < 0 && past(now, frameAt)) {
    const uint16_t ms = skinMs(skin, act, frame);
    if (ms && now - frameAt >= ms) {
      frameAt = now;
      if (++frame >= skinFrames(skin, act)) {
        frame = 0;
        if (mode == ONESHOT && --loops <= 0) next(now);
      }
    }
  }
  switch (mode) {
    case IDLE:
      if (!leaving) idle(now);
      break;
    case WALK: {
      const float step = speed * dt * (target > x ? 1 : -1);
      x += step;
      if ((step > 0 && x >= target) || (step < 0 && x <= target)) {
        x = target;
        if (!leaving) {
          next(now);
        } else if (want < 0) {
          nobody();
          return;
        } else {
          mode = GONE;
        }
      }
      break;
    }
    case SLEEP:
      if (!petSleepTime(now)) {
        oneShot(ACT_WAKE, now);
      } else if (past(now, fxAt)) {
        petZAt((int)x, inBed() ? BED_LIFT : 0, now);
        fxAt = now + 1400;
      }
      break;
    case GONE:
      if (want < 0) {
        nobody();
        return;
      }
      break;
    default: break;
  }
  if (act == ACT_LOVE && mode == ONESHOT && past(now, fxAt)) {
    petHeartAt((int)x, now);
    fxAt = now + 700;
  }
  if (leaving || mode == GONE) return;
  if (moment != M_NONE) {
    stepMoment(now);
  } else if (past(now, nextMoment)) {
    if (mode == IDLE && petIsFree(now) && !friendsBusy() && !petSleepTime(now) && sceneGameX() < 0 && !petTalking(now)) {
      nextMoment = now + random(6, 14) * 60000UL;
      startMoment(random(100) < 45 ? M_TALK : (int)random(M_TALK), now);
    } else {
      nextMoment = now + 5000;
    }
  }
  chatter(now);
}

void mateDraw(TFT_eSprite &band, uint32_t now) {
  if (!here()) return;
  PalLook l;
  l.skin = skin;
  l.act = mode == LOOK ? ACT_LOOK : act;
  l.frame = mode == LOOK ? skinLookFrame(lookDir) : frame;
  l.flip = faceLeft && l.act == ACT_WALK;
  l.bedX = inBed() ? bedX : -1;
  l.x = (int)x;
  l.y = PET_FOOT_Y - skinH() - (inBed() ? BED_LIFT : 0);
  l.fxAt = &fxAt;
  petDrawPal(band, l, now);
}

void mateDrawBubble(TFT_eSprite &band, uint32_t now) {
  if (!here() || petTalking(now) || friendsTalking(now)) return;
  const bool looking = mode == LOOK;
  const PetPoints p = skinPoints(skin, looking ? ACT_LOOK : act, looking ? skinLookFrame(lookDir) : frame, faceLeft && act == ACT_WALK);
  const int headX = (int)x + p.headX * PET_SCALE, headY = PET_FOOT_Y - skinH() - (inBed() ? BED_LIFT : 0) + p.headY * PET_SCALE;
  if (mateTalking(now)) drawBubble(band, text, headX, headY);
  else if (!past(now, nameUntil) || petOutfit(skin).tag == TAG_ALWAYS) petDrawName(band, skin, headX, headY);
}
