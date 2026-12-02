#include "messages.h"

#include <Arduino.h>
#include <Preferences.h>
#include <string.h>

// NVS namespace "msgs": "order" lists the slots newest first, and slot k is in key "m<k>".
namespace {
messages::Head heads[messages::MAX];
uint8_t slots[messages::MAX];
int n = 0;
char cur[sizeof messages::Msg::text];  // the text of message curAt
int curAt = -1;

void key(char *k, uint8_t slot) { snprintf(k, 4, "m%u", slot); }

bool load(uint8_t slot, messages::Msg &m) {
  char k[4];
  key(k, slot);
  Preferences p;
  p.begin("msgs", true);
  const bool ok = p.getBytesLength(k) == sizeof m && p.getBytes(k, &m, sizeof m) == sizeof m;
  p.end();
  m.title[sizeof m.title - 1] = m.text[sizeof m.text - 1] = 0;
  return ok;
}

void store(uint8_t slot, const messages::Msg &m) {
  char k[4];
  key(k, slot);
  Preferences p;
  p.begin("msgs", false);
  p.putBytes(k, &m, sizeof m);
  p.end();
}

void storeOrder() {
  Preferences p;
  p.begin("msgs", false);
  if (n) p.putBytes("order", slots, n);
  else p.clear();
  p.end();
}

void fillHead(messages::Head &h, const messages::Msg &m) {
  h.time = m.time;
  h.opened = m.opened;
  h.titled = m.title[0];
  snprintf(h.lead, sizeof h.lead, "%s", m.title[0] ? m.title : m.text);
}
}  // namespace

void messages::begin() {
  Preferences p;
  p.begin("msgs", false);
  if (p.isKey("list")) p.remove("list");  // the old way, all in one key
  uint8_t s[MAX];
  const size_t len = p.isKey("order") ? p.getBytesLength("order") : 0;
  const int want = len <= MAX ? p.getBytes("order", s, len) : 0;
  p.end();
  n = 0;
  Msg m;
  for (int i = 0; i < want; i++)
    if (s[i] < MAX && load(s[i], m)) {
      slots[n] = s[i];
      fillHead(heads[n++], m);
    }
}

int messages::count() { return n; }
const messages::Head &messages::head(int i) { return heads[constrain(i, 0, MAX - 1)]; }

const char *messages::text(int i) {
  if (i < 0 || i >= n) return "";
  if (curAt != i) {
    Msg m;
    snprintf(cur, sizeof cur, "%s", load(slots[i], m) ? m.text : heads[i].lead);
    curAt = i;
  }
  return cur;
}

void messages::add(uint32_t time, const char *title, const char *text) {
  uint8_t slot = n < MAX ? 0 : slots[MAX - 1];  // the oldest one goes when it's full
  if (n < MAX)
    for (bool used = true; used; slot += used) {
      used = false;
      for (int i = 0; i < n; i++) used |= slots[i] == slot;
    }
  Msg m{};
  m.time = time;
  snprintf(m.title, sizeof m.title, "%s", title);
  snprintf(m.text, sizeof m.text, "%s", text);
  store(slot, m);
  const int keep = min(n, MAX - 1);
  memmove(slots + 1, slots, keep);
  memmove(heads + 1, heads, keep * sizeof heads[0]);
  slots[0] = slot;
  fillHead(heads[0], m);
  n = keep + 1;
  curAt = -1;
  storeOrder();
}

void messages::markOpened(int i) {
  if (i < 0 || i >= n || heads[i].opened) return;
  heads[i].opened = 1;
  Msg m;
  if (load(slots[i], m)) {
    m.opened = 1;
    store(slots[i], m);
  }
}

int messages::unread() {
  int k = 0;
  for (int i = 0; i < n; i++) k += !heads[i].opened;
  return k;
}

int messages::waiting() {
  for (int i = n - 1; i >= 0; i--)
    if (!heads[i].opened) return i;
  return -1;
}

void messages::clear() {
  n = 0;
  curAt = -1;
  storeOrder();
}
