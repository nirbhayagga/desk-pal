#include "letters.h"

#include <Preferences.h>
#include <string.h>
#include "letters_data.h"
#include "theme.h"

namespace {

// Opened letters, by a hash of their date and title (and which of them, if two have the same), so editing or adding letters later
// (an update) doesn't mix up which ones she has read.
constexpr int MAX_OPENED = 120;
uint16_t openedIds[MAX_OPENED];
int nOpened = 0;
bool openedDirty = false;

uint16_t idOf(int i) {
  uint32_t h = 2166136261u;
  for (const char *s : {LETTERS[i].date, LETTERS[i].title})
    for (; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u;
  for (int j = i - 1; j >= 0 && !strcmp(LETTERS[j].date, LETTERS[i].date); j--)
    if (!strcmp(LETTERS[j].title, LETTERS[i].title)) h = (h ^ 1) * 16777619u;
  return (uint16_t)(h ^ (h >> 16));
}

}  // namespace

void letters::begin() {
  Preferences p;
  p.begin("letters", true);
  const size_t n = p.getBytesLength("opened");
  if (n && n <= sizeof openedIds) {
    p.getBytes("opened", openedIds, n);
    nOpened = n / sizeof(uint16_t);
  }
  p.end();
}

void letters::resetOpened() {
  nOpened = 0;
  Preferences p;
  p.begin("letters", false);
  p.clear();
  p.end();
}

int letters::count() { return LETTER_COUNT; }
const char *letters::title(int i) { return LETTERS[i].title; }
const char *letters::body(int i) { return LETTERS[i].body; }
const char *letters::date(int i) { return LETTERS[i].date; }

bool letters::arrived(int i, const tm &t, int wake) {
  long day;
  if (!parseDate(LETTERS[i].date, day)) return false;
  const long today = dayNumber(t);
  if (day != today) return day < today;
  const int at = LETTERS[i].minute >= 0 ? LETTERS[i].minute : wake;
  return t.tm_hour * 60 + t.tm_min >= at;
}

int letters::inbox(const tm &t, int wake, int *out, int max) {
  int n = 0;
  for (int i = LETTER_COUNT - 1; i >= 0 && n < max; i--)
    if (arrived(i, t, wake)) out[n++] = i;
  return n;
}

int letters::waiting(const tm &t, int wake) {
  long today = dayNumber(t);
  for (int i = LETTER_COUNT - 1; i >= 0; i--) {
    long day;
    // Only recent ones are brought over; older unopened letters just sit in the inbox.
    if (arrived(i, t, wake) && !opened(i) && parseDate(LETTERS[i].date, day) &&
        (today - day <= 7 || !strcmp(LETTERS[i].date, FIRST_DAY)))
      return i;
  }
  return -1;
}

bool letters::opened(int i) {
  const uint16_t id = idOf(i);
  for (int k = 0; k < nOpened; k++)
    if (openedIds[k] == id) return true;
  return false;
}

bool letters::firstDayDone() {
  for (int i = 0; i < LETTER_COUNT; i++)
    if (!strcmp(LETTERS[i].date, FIRST_DAY) && !opened(i)) return false;
  return true;
}

void letters::markOpened(int i) {
  if (opened(i)) return;
  if (nOpened == MAX_OPENED) {  // forget the oldest
    memmove(openedIds, openedIds + 1, (MAX_OPENED - 1) * sizeof(uint16_t));
    nOpened--;
  }
  openedIds[nOpened++] = idOf(i);
  openedDirty = true;
  saveOpened();
}

int letters::openedCount() { return nOpened; }
uint16_t letters::openedId(int k) { return openedIds[k]; }

void letters::addOpened(uint16_t id) {
  for (int k = 0; k < nOpened; k++)
    if (openedIds[k] == id) return;
  if (nOpened == MAX_OPENED) return;  // full: not swapped back and forth between the two boards
  openedIds[nOpened++] = id;
  openedDirty = true;
}

void letters::saveOpened() {
  if (!openedDirty) return;
  openedDirty = false;
  Preferences p;
  p.begin("letters", false);
  p.putBytes("opened", openedIds, nOpened * sizeof(uint16_t));
  p.end();
}
