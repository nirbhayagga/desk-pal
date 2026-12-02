// The board's Wi-Fi and update modules (net.h, ota.h), for the desktop build: the computer is
// always online, there's no Wi-Fi to set up, and the app doesn't update itself. The setup page
// is the board's own (portal.cpp, served on this computer: shim/WebServer.h); weather and ntfy
// messages are in netbg_desk.cpp.
#include <string.h>
#include "net.h"
#include "netbg.h"
#include "ota.h"
#include "settings.h"

namespace net {
static bool told = false;
void begin() {}
void loop(uint32_t) {}
bool online() { return true; }
const char *current() { return "this computer"; }
bool justConnected() {
  if (told) return false;
  told = true;
  return true;
}
int count() { return 1; }
const char *ssid(int i) { return i == 0 ? "this computer" : ""; }
void forget(int) {}
void forgetAll() {}
void add(const char *, const char *) {}
void hold(bool) {}
const char *status() { return "Using this computer's internet"; }
}  // namespace net

namespace ota {
void begin() {}
bool loop(uint32_t) { return false; }
bool enabled() { return false; }
bool check(bool, char *msg, size_t n, void (*)(const char *, int)) {
  if (msg && n) strncpy(msg, "The desktop app doesn't update itself.", n - 1), msg[n - 1] = 0;
  return false;
}
const char *lastMessage() { return ""; }
}  // namespace ota
