#include "reminders.h"

#include <Arduino.h>
#include <Preferences.h>
#include <string.h>

namespace {
reminders::Reminder list[reminders::MAX];
int n = 0;

void save() {
  Preferences p;
  p.begin("rem", false);
  if (n) p.putBytes("list", list, n * sizeof list[0]);
  else p.remove("list");
  p.end();
}
}  // namespace

void reminders::begin() {
  Preferences p;
  p.begin("rem", true);
  const size_t len = p.isKey("list") ? p.getBytesLength("list") : 0;
  n = len % sizeof list[0] == 0 ? min((int)(len / sizeof list[0]), MAX) : 0;
  if (n) p.getBytes("list", list, n * sizeof list[0]);
  p.end();
  for (int i = 0; i < n; i++) list[i].text[sizeof list[i].text - 1] = list[i].date[sizeof list[i].date - 1] = 0;
}

int reminders::count() { return n; }
const reminders::Reminder &reminders::get(int i) { return list[constrain(i, 0, MAX - 1)]; }

void reminders::set(const Reminder *l, int k) {
  n = constrain(k, 0, MAX);
  if (n) memcpy(list, l, n * sizeof list[0]);
  save();
}

bool reminders::due(const tm &t, Reminder &out) {
  const int minute = t.tm_hour * 60 + t.tm_min;
  char today[11];
  strftime(today, sizeof today, "%Y-%m-%d", &t);
  for (int i = 0; i < n; i++) {
    const Reminder &r = list[i];
    if (r.minute != minute) continue;
    if (r.days ? !(r.days & (1 << t.tm_wday)) : strcmp(r.date, today)) continue;
    out = r;
    if (!r.days) {  // a one-off: shown once, then gone from the list
      memmove(list + i, list + i + 1, (n - i - 1) * sizeof list[0]);
      n--;
      save();
    }
    return true;
  }
  return false;
}
