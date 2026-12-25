// A personal Windows build updates itself from your own update server (ota/README.md), the way
// the boards do: a signed manifest names the newest desk-pal.exe for this copy's channel, and a
// newer one is downloaded, checked against its hash, swapped in next to the running one (which
// stays as desk-pal.exe.old), and the app restarts into it. Only when desktop/stage.py found DESK_OTA_CHANNEL and
// DESK_OTA_TOKEN in the profile's secrets.h; every other build has none of this.
#pragma once
#include <stdint.h>
#include <string>

namespace selfup {
bool enabled();
// Blocks (curl): checks, and installs a newer build. 1: installed, restart to run it; 0: nothing
// newer; -1: it failed. msg says which, for the settings page. installedBefore is the build the
// last install put in place (0: none), and installed is the one this call did, to remember.
int run(std::string &msg, uint32_t installedBefore, uint32_t &installed);
}  // namespace selfup
