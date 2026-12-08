// Letters written ahead of time (letters/letters.txt, built in by tools/make_letters.py). Each
// one arrives on its day: the pet brings it and holds it until she taps the pet, and every
// letter that has arrived stays in the inbox.
#pragma once
#include <stdint.h>
#include <time.h>

namespace letters {

constexpr const char *FIRST_DAY = "2000-01-01";  // "first" in the letters file: brought over on her first day

void begin();
int count();  // all of them, arrived or not
const char *title(int i);
const char *body(int i);
const char *date(int i);
bool arrived(int i, const tm &t, int wakeMinute);
int inbox(const tm &t, int wakeMinute, int *out, int max);  // arrived ones, newest first
int waiting(const tm &t, int wakeMinute);                   // the newest unopened one, or -1
bool opened(int i);
bool firstDayDone();  // every first-day letter is opened (the tour waits for that)
void markOpened(int i);
int openedCount();  // for the other board of a house (house.h): what's been read, by id
uint16_t openedId(int k);
void addOpened(uint16_t id);  // then saveOpened
void saveOpened();
void resetOpened();  // every letter unread again (serial "reset letters", before wrapping the gift)

}  // namespace letters
