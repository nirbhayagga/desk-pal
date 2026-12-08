// Phone setup. The board makes its own Wi-Fi network, locked with a new random password each
// time (shown on screen, with a QR code a phone's camera can join from), and serves a settings
// page on it. Everything travels inside that network's WPA2 encryption, so the page can be plain
// HTTP without the full-screen warnings a self-signed HTTPS certificate brings. Only a phone on
// that network gets the page, and it turns itself off after 10 minutes with nobody using it.
#pragma once
#include <ArduinoJson.h>
#include <stdint.h>

namespace portal {

void start(uint32_t now);
void stop();
void loop(uint32_t now);
bool on();
int phones();                // phones on its network
bool justSaved();            // true once after a phone saves (the screen says so)
const char *ssid();
const char *pass();
const char *qrText();        // "WIFI:T:WPA;S:...;P:...;;", what the QR code holds
void allowLan(bool on);      // serial "portal lan": answer on the home network too (testing, until restart)
const char *apply(JsonDocument &in);      // settings from the other board of a house, as the page would send them
void buildReminders(JsonDocument &d);     // d["rem"], as the page gets them
bool cityKnown(const char *name);         // a skyline in this build
void debugState();           // serial "api state": what the page would get
void debugWifi(const char *json);  // serial "api wifi {...}": as if the page added a network
void debugSave(const char *json);  // serial "api save {...}": as if the page saved it
void debugCity(const char *q);     // serial "api city <name>": the city search

}  // namespace portal
