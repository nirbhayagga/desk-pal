// Updates over Wi-Fi. The server (ota/worker.js) keeps, per channel, a manifest signed with the
// key from tools/ota_publish.py: the build number and the app and asset pack files by size and
// SHA-256. A newer build is written to the other app slot and boots on trial: it has to run for
// two minutes, or the bootloader goes back to the old one (and that build is skipped after).
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace ota {

void begin();                  // in setup()
bool loop(uint32_t now);       // true once, when a new build has run long enough to keep
bool enabled();                // a server and a key are set
// Checks the server. install: also downloads and writes a newer build or a changed pack, and
// restarts. progress (may be null) is called while it downloads, with what and a percent.
// Returns false on a failure; msg says what happened either way.
bool check(bool install, char *msg, size_t n, void (*progress)(const char *what, int pct));
const char *lastMessage();     // the last check's msg, for the phone page

}  // namespace ota
