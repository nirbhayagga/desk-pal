// What the shims (shim/) need from the desktop app (desk.cpp), and what it needs from them.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string>

namespace host {
// The app's clock: real time plus everything delay() skipped over (delay never sleeps, so the
// browser build doesn't freeze), or a scripted clock in headless runs.
uint32_t nowMs();
void skip(uint32_t ms);
bool touch(int &x, int &y);   // the finger (mouse) on the 320x240 screen
bool bootButton();            // the BOOT button (a key)
int light();                  // the light sensor, 0-4095
void backlight(int level);    // 0-255
void pinWrite(int pin, int value);  // the RGB LED
void restart();
int serialAvailable();
int serialRead();
void serialWrite(const char *s, size_t n);
const uint8_t *pack(size_t &len);  // the art pack
void openUrl(const char *url);     // in the browser
std::string prefsPath();           // "" keeps settings in memory only
void notify(const char *title, const char *text);  // a message came in (UTF-8)
void heartSent(bool ok);
void ring();                       // the chime alone: a reminder, an alarm
void popup(const char *title, const char *text);  // a system notification, no sound
void palSays(const char *s, uint32_t ms, uint32_t delay);  // the pal has something to say (screen letters), and it isn't in its room
bool isHeadless();                                // a scripted run: no window, no network checks
}  // namespace host

namespace prefs {
void save();  // writes the settings file if anything changed
}
