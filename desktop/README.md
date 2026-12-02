# Desk Pal on a computer

The same clock and pixel pals as the board, in a window on Windows, macOS or Linux (Intel and
ARM), or in a browser. It runs the board's own firmware (`src/`), built for the computer, so it
looks and behaves the same pixel for pixel. The mouse is the finger.

It's the public build: the public pals, no personal letters, no saved Wi-Fi or keys.

## Getting it

Each release has:

| File | For |
| --- | --- |
| `desk-pal-windows-x86_64.zip` | Windows 10 and 11 on Intel or AMD |
| `desk-pal-windows-arm64.zip` | Windows 11 on ARM (Snapdragon) |
| `desk-pal-macos.zip` | macOS 11 and later, Apple silicon and Intel (one app) |
| `desk-pal-linux-x86_64.tar.gz` | Linux on Intel or AMD (glibc 2.39 or later: Ubuntu 24.04, Fedora 40) |
| `desk-pal-linux-arm64.tar.gz` | Linux on ARM (Raspberry Pi 5 with a 64-bit OS, and so on) |
| `desk-pal-web.zip` | the browser demo (a static page: any web host) |

The apps aren't signed, so the first start needs one extra step:

- **Windows:** "Windows protected your PC": More info, then Run anyway.
- **macOS:** right-click the app, Open, then Open again. Or once in Terminal:
  `xattr -dr com.apple.quarantine "Desk Pal.app"`.
- **Linux:** `tar xzf desk-pal-linux-*.tar.gz && ./desk-pal`.

## Using it

Click the screen to touch it; everything works as on the board (tap the pal, the menu, the inbox).

| Key | Does |
| --- | --- |
| B (hold) | the BOOT button (hold it 3 s for touch setup, as on the board) |
| W | the pal walks out along the top of the taskbar |
| T | keep the window on top of the others |
| M | sounds on or off |
| S | save a screenshot to your Pictures folder |
| , (comma) | settings |
| 1 to 4 | window size |
| H | help |

There's also a tray menu (the pal's face near the clock): show the clock, walk on the taskbar,
always on top, sounds, settings, quit. On GNOME the tray needs the AppIndicator extension; the
keys do the same things.

**The pal on the taskbar:** it walks back and forth along the top of the taskbar (the Dock on
a Mac), looks around, waves, and sleeps at bedtime. Click it to pet it; double-click it for the
clock. Closing the clock window while it's out leaves it walking; the tray menu or a double-click
brings the clock back. On Linux this uses X11 (XWayland under Wayland), since Wayland doesn't let
an app place its own windows; the see-through background needs a compositor (every current
desktop has one).

**Settings** open in your web browser, served by the app on this computer only
(`http://127.0.0.1:8585/` or the next free port). It's the board's phone page, without the
Wi-Fi part: there's no Wi-Fi to set up, the clock comes from the computer, and the time zone is
the computer's on the first start.

**Letters and messages:** a letter on its day, or a message to the ntfy topic (settings,
Messages), plays a chime and shows a notification when the window isn't in front.

**Hearts with a board:** give the desktop the board's two topics the other way round: its
"Topic for messages" is the board's "Topic for hearts back", and its "Topic for hearts back" is
the board's "Topic for messages". A heart sent on the board then arrives on the desktop as a
message, and the heart button at the end of that message sends one back to the board.

Settings are kept in `settings.bin` in the app's folder (`%APPDATA%\Desk Pal\Desk Pal\`,
`~/Library/Application Support/Desk Pal/Desk Pal/`, `~/.local/share/Desk Pal/Desk Pal/`).
`--settings FILE` keeps them somewhere else. The browser demo keeps nothing.

Started from a terminal, the app reads the board's serial commands from it (`where`,
`time 2026-12-25 08:00:00`, `msg Title|text`, `room 2`, `city 7`...), and its log goes there.

## Building it

It needs CMake 3.20 or later, a C++17 compiler (GCC or Clang; on Windows, MSYS2), Python 3,
zlib and SDL 3.2 or later. With `-DDESK_FETCH_SDL=ON` CMake builds SDL itself.

```sh
cmake -S desktop -B build/desktop -DCMAKE_BUILD_TYPE=Release
cmake --build build/desktop -j
./build/desktop/desk-pal
```

- **Linux:** the distribution's `SDL3-devel` / `libsdl3-dev`, or `-DDESK_FETCH_SDL=ON` with the
  X11, Wayland and audio development packages (the list is in `.github/workflows/desktop.yml`).
- **macOS:** Xcode's command line tools; `-DDESK_FETCH_SDL=ON`, or `brew install sdl3`. For one
  app for both kinds of Mac: `-DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"`.
- **Windows:** MSYS2's UCRT64 shell (CLANGARM64 on ARM):
  `pacboy -S toolchain:p cmake:p ninja:p zlib:p python:p`, then `-G Ninja -DDESK_FETCH_SDL=ON`.
  The result is one `.exe` with nothing else to carry around.
- **Browser:** with Emscripten, `emcmake cmake -S desktop -B build/web` and build. Serve
  `desk-pal.html`, `.js` and `.wasm` from any web server.

`desktop/stage.py` copies `src/` into the build folder before each build and makes the public
art pack, letters and pages there, so a board build's private files never get in.

## Screenshots without a window

```sh
./build/desktop/desk-pal --headless script.txt
```

The script is serial commands, one a line, plus:

| Line | Does |
| --- | --- |
| `wait MS` | runs that long (on a clock of its own: a script runs as fast as it can) |
| `shot FILE.png [ZOOM]` | saves the screen |
| `frames PREFIX N MS [ZOOM]` | N screenshots MS apart, `PREFIX-000.png` on (for a GIF) |
| `touch X Y` / `release` | the finger down at a point, and up |
| `boot down` / `boot up` | the BOOT button |

A headless run always starts at 2026-11-23 08:00 UTC, with the clock stopped between commands,
so a script gives the same pictures whenever it's run; `time` sets the date for a scene.
`tools/make_media.py` uses this to make the pictures in `docs/media/`.

## How it's put together

`desk.cpp` is the app: the window, the taskbar pal, the tray, sounds, notifications. The
firmware's hardware libraries are replaced by small stand-ins in `shim/`: `TFT_eSPI` (the screen,
with the library's drawing and font code so the pixels match), `XPT2046_Touchscreen` (the mouse),
`Preferences` (a file), `WebServer` (the settings page, on this computer only), `HTTPClient`
(the computer's `curl`, for weather and messages), and the clock and time zones
(`shim/force.h`). `net_desk.cpp` and `netbg_desk.cpp` stand in for the Wi-Fi and background
network modules. Firmware code that differs on the desktop is marked `#ifdef DESKTOP`.
