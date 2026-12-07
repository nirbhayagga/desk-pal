// Wi-Fi without ever getting stuck: up to four saved networks (home, work, a phone's hotspot),
// tried in the background by signal strength, so the clock and the pet run while it's offline.
// New networks come in through the phone page (portal.h).
#pragma once
#include <stdint.h>

namespace net {

constexpr int MAX_NETS = 4;

void scrub();                 // at startup: really erases what was deleted (a forgotten network's password)
void begin();                 // starts trying the saved networks in the background
void loop(uint32_t now);

bool online();
const char *current();       // the network it's on, or ""
bool justConnected();        // true once after each new connection: sync the clock, fetch the weather

int count();
const char *ssid(int i);
void forget(int i);
void forgetAll();            // and the board's own saved copy (BOOT held 10 s)

void add(const char *ssid, const char *pass);  // saves it and tries it right away
void hold(bool on);           // while the phone page is up: no background retries (they'd move its channel)
const char *status();         // "Connected to Home", "Trying Home...", "Couldn't join Home", "Offline"

}  // namespace net
