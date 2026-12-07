// Little sounds through the board's speaker plug (the desktop app has its own: desktop/desk.cpp).
// Made on the spot and played by a task of their own, so nothing on the screen waits for them.
#pragma once
#include <stdint.h>

namespace sound {

enum Kind : uint8_t {
  NONE,
  CHIRP,     // she tapped or petted the pal
  SENT,      // a heart went out
  WIN, JACKPOT,
  HEART,     // a heart came in
  LETTER,    // a letter or a message
  REMINDER,
  ALARM,     // one ring of it
  COUNT
};

void begin();              // the amplifier off until there's something to play
void quiet(bool night);    // at night only reminders and alarms make a sound
// A new one waits for the one playing; a chirp doesn't wait. Level: SoundMode, or -1 for the setting.
void play(Kind k, float pitch = 1, int level = -1);
void stop();

}  // namespace sound
