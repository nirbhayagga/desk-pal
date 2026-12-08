// Several of these in one house: two boards, or up to four with the computer app counted in. Give
// them the same house code (the phone page) on the same Wi-Fi, and they find each other and share
// what the settings say: one pal who walks between them (or one each, who visit), settings,
// letters, alarms, and the screens going off. Each works by itself when the others are off or away.
//
// What's shared is split into sections (names and dates, the place, the pals' outfits...), each
// with a version: the time it was last changed. Every few seconds each tells the others its
// versions, and whoever is behind asks for the newer one. Letters are merged instead: read on one
// is read on all. Things that happen once (the pal at the door, an alarm turned off) are events,
// sent again until they're answered.
//
// Packets are locked with the code (seal.h) and carry both ends' session numbers (new at every
// start) and a counter, so an old packet played back is ignored.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace house {

constexpr int MAX_OTHERS = 3;
enum PalMode : uint8_t { PALS_ONE, PALS_EACH, PALS_APART, PALS_COUNT };  // one between them, one each, not shared
enum Event : uint8_t { EV_HAND, EV_CALL, EV_VISIT, EV_HOME, EV_SAY, EV_ALARM, EV_SEEN, EV_SCREEN };
enum Answer : uint8_t { AN_NO, AN_YES, AN_ASLEEP, AN_BUSY, AN_NONE = 255 };  // AN_NONE: it never answered

struct Here {       // what's going on on this board (main.cpp, every loop)
  uint8_t room;
  bool dark;        // the screen is off, or only a night clock
  bool night, bedSoon;
  bool changing;    // the pal is walking to another room
  bool busy;        // a page, a letter, a reminder or an alarm
  bool fixed;       // the room is one she picked, not Auto or Shuffle
  uint32_t touched; // millis() of the last touch
};

void begin();                                // after Wi-Fi has started (the random numbers want the radio)
void loop(const Here &here, uint32_t now);
void leave();                                // tells the others it's going (the computer app, closing)
bool on();                                   // there's a house code
bool linked();                               // somebody else is there
uint32_t rooms();                            // bits: the rooms the others show
uint32_t roomsTaken();                       // of those, the ones this one gives way to
bool holdLetters(uint32_t now);              // just started, finding out what's been read on the others
const char *status();                        // for the phone page
bool codeOK(const char *typed, char *out, size_t n);  // cleaned up (no dashes or spaces); false: too short or too long
void tell(Event e, const void *data, size_t n, uint32_t to = 0);  // to one of the others, or all of them
void reminderFired();                        // a one-time one leaves the list: not told until the others' have gone off too
void lettersReset();                         // every letter is unread again: on the others too
void forget();                               // a fresh start (serial "reset settings")
void debug(const char *what, uint32_t now);  // serial "house ..."

// The pals (housepal.cpp).
void palStep(const Here &here, uint32_t now);
bool palTap(uint32_t now);                   // a tap in a room with no pal: calls it over
bool palEdge(int side, uint32_t now);        // a double-tap at an edge (-1 left, 1 right): next door, if there's one that way
bool palAway(char *line, size_t n);          // it's on another one: what to say about that
bool palGoOut(uint32_t now);                 // the desktop app: it leaves its room for the computer's desktop; false: not here
void palComeIn();                            // and comes back
bool palIsOut();
bool palCalledIn();                          // she tapped the empty room (once): it's on its way in
void palGuestLeft();                         // friends.cpp: the pal that came over is on its way home
uint8_t palEvent(Event e, uint32_t from, const uint8_t *data, size_t n, uint32_t now);
void palAnswer(Event e, uint32_t from, uint8_t answer, uint32_t now);

// The others, for the pals.
struct Member {
  uint32_t id;
  int skin;       // the pal that's out there, or -1
  uint8_t room;
  bool dark, computer;
};
int members(Member *out);                    // up to 3, left to right
bool member(uint32_t id, Member &out);       // false: it's not there (now)
int sideOf(uint32_t id);                     // it's on the left (-1) or the right (1) of this one
uint32_t neighbor(int side);                 // the next one that way, or 0
int rank(int &of);                           // this one's number among those there, by id: 0 is first
uint32_t me();
// Where the one pal is (PALS_ONE): who has it, and how many times it has moved (the newest wins).
extern uint32_t palVer, palOwner;

}  // namespace house
