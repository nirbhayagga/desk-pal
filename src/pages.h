// The menu and its pages. They cover the top of the screen (the pet stays live in the band
// underneath, so outfit changes show right away), except a letter, which fills the screen.
#pragma once
#include <stdint.h>

enum Page : uint8_t {
  PG_NONE, PG_MENU, PG_TIPS, PG_OUTFIT, PG_NAME, PG_SET1, PG_SET2, PG_WIFI, PG_PHONE, PG_TIME, PG_INBOX,
  PG_LETTER, PG_SLOTS, PG_CARD, PG_FOOD, PG_DRINKS, PG_TOUR, PG_SEND, PG_WRITE
};
enum TourEvent : uint8_t { TE_PET, TE_FOOD, TE_WALK };
extern Page page;

void pageOpen(Page p, uint32_t now);
void pageClose();
void pageRedraw();  // the whole screen again, whatever page is open
void pageOpenLetter(int letter, uint32_t now, bool fromInbox);
void pageOpenMessage(int msg, uint32_t now, bool fromInbox);  // messages.h; it reads like a letter
void pageOpenCard(uint32_t now);
// The quick tour: after the welcome letter the first time (and from How to play). Some steps wait
// for her to try it; main reports those taps. pageTourBand draws its arrow over the band.
void pageStartTour(uint32_t now);
void pageTourEvent(TourEvent e, uint32_t now);
void pageTourBand(uint32_t now);
void pageTourReset();  // shows it again after the welcome letter (serial "reset letters")
bool pageCardDone(long day);  // she already tapped the card today
long pageCardDay();           // the last day she tapped it
void pageCardSeen(long day, uint32_t now);  // she tapped it on the other board (house.h)
bool pageTourDone();
void pageTourSeen();          // the same for the tour

bool pageFullScreen();  // the band shows the page too
bool pageBandDirty();   // a full-screen page changed since the band last drew it (clears the flag)
void pageDraw(int y0);  // the rows y0.. of the screen, into the canvas
void pageUpdate(uint32_t now);  // timeouts, spinning reels, held buttons

void pagePress(int x, int y, uint32_t now);  // a finger comes down on the page
void pageRelease(int x, int y, uint32_t heldMs, uint32_t now);
// The desktop app's real keyboard, while a page with the on-screen one is open.
bool pageTyping();
void pageKey(char ch, uint32_t now);  // a letter (its case is kept), space, . ? !, '\b' delete, '\n' save or send, 27 cancel
