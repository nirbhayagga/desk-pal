// What the pets say in their speech bubbles. A bubble stays up for a few seconds, or until
// the screen is touched.
#pragma once
#include <TFT_eSPI.h>
#include "theme.h"

struct TalkCtx {
  int minute = 720, wake = 420, bed = 1380;  // minutes after midnight
  bool rain = false, snow = false, hot = false, cold = false, windy = false, uv = false;
  const Theme *theme = nullptr;
};
void talkSet(const TalkCtx &c);
void talkDebugMix();
const char *talkServe(int item, bool wanted);  // "Mmm, sushi!", or happier when it was craving it  // serial "langs": the language of 1000 lines, by count

// Her name and her nicknames (settings.h), one at a time; the text lives until the next call, and
// is "" when she has no name set.
const char *herNameAt(int k);       // the k-th, going around
const char *herNameFor(int skin);   // what this pal calls her: its own name for her, or the next one in turn

enum TalkEvent : uint8_t {
  TK_RANDOM,   // something for the time of day, the weather or the holiday
  TK_MORNING, TK_BEDSOON, TK_NIGHT, TK_PETTED, TK_FED, TK_SODA, TK_LETTER, TK_WIN, TK_JACKPOT, TK_FOUNTAIN,
  TK_HELLO, TK_BYE
};
const char *talkLine(TalkEvent e);  // a random pick for the event; the text lives until the next call

// Two lines that go together, for friends who drop by.
void talkPair(const char *&first, const char *&reply);

// A speech bubble with its tail pointing down at (tipX, tipY), kept on screen.
void drawBubble(TFT_eSprite &band, const char *s, int tipX, int tipY);
