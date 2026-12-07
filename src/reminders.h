// Reminders she sets on the phone page: at the time, the pet says it in a bubble (again every
// few minutes) and line 2 shows it, until she taps the pet or half an hour passes. One that
// rings is an alarm: it keeps on until she touches the screen (main.cpp alarmStart).
#pragma once
#include <stdint.h>
#include <time.h>

namespace reminders {

constexpr int MAX = 8;
struct Reminder {
  uint16_t minute;  // after midnight
  uint8_t days;     // bit 0 Sunday .. bit 6 Saturday; 0: once, on `date`
  uint8_t ring;     // 1: an alarm
  char date[11];    // "YYYY-MM-DD", for a one-off
  char text[33];    // screen encoding (text.h toScreen)
};

void begin();
int count();
const Reminder &get(int i);
void set(const Reminder *list, int n);  // replaces them all, and saves
bool due(const tm &t, Reminder &out);   // the one for this minute, if any (a one-off is used up)

}  // namespace reminders
