// What main.cpp shares with the menu pages.
#pragma once
#include <TFT_eSPI.h>
#include <time.h>
#include "theme.h"

extern TFT_eSPI tft;
extern TFT_eSprite canvas;  // 320x94: the band each frame, and the rest of the screen in strips
extern Theme theme;
extern bool topDirty;       // redraw everything above the band
extern bool screenOff;

bool clockKnown();                // the time is set, by the network or by hand
void clockSetLocal(const tm &t);  // set by hand (the Time page)
time_t clockLastSaved();          // the last time saved before a restart (0: none), a starting point for the Time page
void clockSetEpoch(time_t t);     // set from a phone's clock (the phone page)
// After the phone page saves: redo the theme and the sky; place: fetch the weather again too.
void appSettingsChanged(bool place);
void appCheckUpdate();  // the phone page's "Check for updates": the main loop checks, and installs
void appSendHeart();   // to the reply topic (ntfy); the pet says how it went
bool appSendNote(const char *text);  // a short note, the same way (pages: Letters, Send); false: too soon after the last one
bool appHeartsOn();    // a reply topic is set
// For the other board of a house (house.h).
void appNote(const char *s, uint32_t ms);  // on the line under the counter, for that long
bool appBusy();                  // a page, a letter, a reminder, an alarm, or the screen is off
void appLetterDown();            // the pal is going next door: it leaves the letter, to bring again later
void appPalMoved();              // the pal just came in
void appHouseAlarm(bool snooze, int minute, uint32_t now);  // the alarm set for that minute was stopped over there
void appHouseSeen();             // and a reminder
void appHouseScreen(bool off, uint32_t now);

extern const char *const DAY_NAMES[7];
extern const char *const MONTH_NAMES[12];
