// The other pets: one drops by now and then to say hi, share a soda, play or hug, then heads
// home. On holidays they all come out for a little party, and on her birthday and your
// anniversary they stay out with the card until she taps it.
#pragma once
#include <TFT_eSPI.h>

void friendsAllow(bool allowed, bool holiday, uint32_t now);  // once a minute: may they come over?
void friendsUpdate(uint32_t now);
void friendsDraw(TFT_eSprite &band, uint32_t now);         // behind the main pet
void friendsDrawBubbles(TFT_eSprite &band, uint32_t now);  // after everything else
void friendsHush();
bool friendsTap(int x, int y, uint32_t now);  // a tap on one of them: it hops

void friendsVisit(uint32_t now);  // someone drops by now
bool friendsVisitFrom(int skin, int side, uint32_t now);  // the other board's pal (house.h), in from that side and back out of it
// Everyone comes out. ms = 0 stays until friendsEnd. The lines take turns in speech bubbles.
void friendsParty(uint32_t now, uint32_t ms, const char *const *lines, int nLines);
void friendsEnd(uint32_t now);  // everyone waves and heads home
bool friendsBusy();             // a visit or a party is on
bool friendsHas(int skin);      // that one is here as a friend
bool friendsTalking(uint32_t now);
