// The pet: wanders the grass, follows a finger, loves being petted, eats, sips a soda,
// brings letters, talks in speech bubbles, dresses for the weather and the holidays, and
// sleeps at night (in its own bed in the bedroom).
#pragma once
#include <TFT_eSPI.h>
#include "draw.h"
#include "skins.h"
#include "theme.h"

constexpr int PET_FOOT_Y = 82;  // the band row the pet stands on

void petBegin(int bandY, int bandW);

// Call every loop with the current touch state, in screen coordinates.
void petTouch(bool down, int x, int y, uint32_t now);

void petSetSleepy(bool sleepy);  // night: sleeps unless played with in the last minute
void petSetCold(bool cold);      // a scarf, and a shiver now and then
void petSetParty(bool party);    // celebrates now and then
void petSetHat(Hat hat);         // holiday hat
void petSetWeather(bool rain, bool sunny);  // umbrella hat, sunglasses
void petSetBed(int x);           // the middle of its bed on screen, or -1 for none (it sleeps where it is)

void petCelebrate(uint32_t now);
void petFeed(uint32_t now);     // walks to the middle and eats
void petSoda(uint32_t now);     // walks to the middle and has a soda (SODA)
void petServe(int item, uint32_t now);  // a dish at a little table, or a drink (food.h)
void petDeliver(uint32_t now);  // walks in with a letter and holds it until she taps it
void petHoldLetter(bool hold);  // shows the letter in its paws (a letter waiting from before a restart)
bool petLetterTapped();         // she tapped it while it held a letter (once per tap)
void petEnter(uint32_t now);    // walks in from the side (a new room)
void petEnterFrom(int side, uint32_t now);  // from the left (-1), the right (1) or either (0)
bool petLeave(bool right, uint32_t now, bool carry = false);  // walks off that side, to the next room (carry: even with a letter in its paws); false if it can't now
bool petLeaving();              // walking out (until petEnterFrom, or something else to do)
bool petOffstage();             // walked all the way out
// Next door, on the other board of a house (house.h): it isn't drawn and does nothing here.
void petSetAway(bool away);
bool petAway();
void petArrive(int side, const char *line, uint32_t now);  // back from there, from that side; says line (nullptr: hello)
bool petWanted();               // she gave it something while it was away (once): it gets it when it arrives
void petSetNextDoor(uint64_t friends, uint64_t out);  // bits: friends who are the others' to invite, and the pals that are out there
uint64_t petNextDoor();
void petSetGame(int x);         // where it plays games on screen (the middle), or -1 (only the game room)
void petAct(int act, uint32_t now);  // plays one animation
void petSetSkin(int skin, uint32_t now);  // switches pets and remembers it
void petCycle(int dir, uint32_t now);     // the next (or previous) pet that lives here
int petSkin();
// Who lives here (the ones she switches between) and who drops by as a friend, one bit per pet.
uint64_t petHomeSet();
uint64_t petVisitSet();
void petSetSets(uint64_t home, uint64_t visit);  // saved; home must have at least one pet
void petReset(uint32_t now);  // names, outfits, who lives here and visits: back to the build's defaults
// Two or three who live together: when one is out, the others come along (mate.h). Saved; off unless
// she picks it. Kept as rings: each one points at the next of its household and the last at the first.
constexpr int HOUSEHOLD = 3;                // the most who live together
int petMate(int skin);                      // one this one lives with, or -1
int petMates(int skin, int out[2]);         // all of them (0 to 2), lowest first
int petHousehold(int skin);                 // the lowest-numbered pal of its household (itself when it lives alone)
void petPair(int a, int b);                 // a moves in with b and whoever b lives with, if there's room; b -1: a lives alone
void petLink(int8_t with[64], int a, int b);  // the same in a list of everyone's (no room: nothing changes)
void petUnlink(int8_t with[64], int a);       // a lives alone; the ones it leaves stay together
void petSetMates(const int8_t with[64]);    // all of them at once
uint64_t petOutThere();                     // bits: the pals the other boards have out (one each only)
inline bool petLivesHere(int s) { return s >= 0 && s < 64 && (petHomeSet() >> s & 1); }
inline bool petVisits(int s) { return s >= 0 && s < 64 && (petVisitSet() >> s & 1); }

// Friends visiting: the host stays put, faces its guest and joins in.
void petHost(bool on);
void petWalkTo(int x, uint32_t now);
int petX();  // left edge on screen
bool petAsleep();

// Speech bubbles. They hide after ms, or when the screen is touched.
void petSay(const char *s, uint32_t now, uint32_t ms = 6000, uint32_t delay = 0);
void petHush();

// Dress up: each pet keeps its own outfit. Auto follows the holidays and the weather.
enum HatPick : uint8_t {
  HP_AUTO, HP_NONE, HP_SANTA, HP_WITCH, HP_PARTY, HP_HEARTS, HP_NIGHTCAP, HP_LEPRECHAUN, HP_BUNNY, HP_FLOWERS,
  HP_SHOWGIRL, HP_COUNT
};
enum Pick : uint8_t { PK_AUTO, PK_ON, PK_OFF, PK_COUNT };
enum TagPick : uint8_t { TAG_BRIEF, TAG_ALWAYS, TAG_COUNT };  // the name over its head
struct Outfit {
  uint8_t hat = HP_AUTO, scarf = PK_AUTO, shades = PK_AUTO, tag = TAG_BRIEF;
};
Outfit petOutfit(int skin);
void petSetOutfit(int skin, const Outfit &o, uint32_t now);
int petHatPicks();                   // HP_COUNT, and the hats the pack adds after them
const char *petHatName(int pick);    // "" for the app's own (pages.cpp names those)
PropId petHatProp(int skin, Act a);  // what this pet wears on its head right now (PROP_COUNT: nothing)

constexpr int PET_NAME_MAX = 10;
const char *petName(int skin);        // the name she gave it, or its default name
const char *petCustomName(int skin);  // "" if she hasn't renamed it
void petSetName(int skin, const char *name, uint32_t now);  // "" goes back to the default name
const char *petCallsHer(int skin);    // the name this one always uses for her, or "": it takes turns (talk.h herNameFor)
void petSetCallsHer(int skin, const char *name);
// For the one it lives with (mate.cpp), which is drawn and behaves like it.
struct PalLook {
  int skin;
  Act act;
  int frame;
  bool flip;
  int x, y;
  int bedX = -1;         // tucked into the bed there
  bool letter = false;   // holding one
  uint32_t *fxAt;        // when its next bubble (or puff of steam) is due
};
void petDrawPal(TFT_eSprite &band, const PalLook &l, uint32_t now);
void petDrawName(TFT_eSprite &band, int skin, int headX, int headY);
int petLoops(Act a);                 // how many times an animation repeats
int petGoal();                       // where it is, or is walking to (left edge; far off screen when away)
bool petSleepTime(uint32_t now);     // night, and nobody has played with it in the last minute
bool petIsCold();
bool petIsFree(uint32_t now);        // just standing around
void petStir(uint32_t now);          // awake for a minute, like any touch
void petPlace(int x);                // stands there now (trading places)
int petDirFrom(int left, int sx, int sy);  // which way a pal at left looks to see that point
void petHeartAt(int left, uint32_t now);
void petZAt(int left, int lift, uint32_t now);

bool petEating();    // the bowl is in its paws, not on the grass
bool petDrinking();  // same for the can

void petUpdate(uint32_t now);                 // behavior; call every loop
void petDraw(TFT_eSprite &band, uint32_t now);  // draws into the band sprite
bool petTalking(uint32_t now);  // its speech bubble is up (friends wait for it)
void petDrawBubble(TFT_eSprite &band, uint32_t now);  // after everything else in the band
