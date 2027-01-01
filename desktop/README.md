# Desk Pal on a computer

The same clock and pixel pals as the board, in a window on Windows, macOS or Linux (Intel and
ARM), or in a browser. It runs the board's own firmware (`src/`), built for the computer, so it
looks and behaves the same pixel for pixel. The mouse is the finger.

The releases are the public build: the public pals, no personal letters, no saved Wi-Fi or keys.
For your own people there's a personal build with your pals and letters ([below](#your-own-build)).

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

The window is just the screen. Click it to touch it; everything works as on the board (tap the pal,
the menu, the inbox). With the mouse on it, a small bar shows above it: drag that to move the window
(or drag anywhere with the right button). Its buttons are the pal on your desktop, the size, on top of
other windows, settings, help and closing it. The screen's rim lights up when the board's RGB light would.

| Key | Does |
| --- | --- |
| B (hold) | the BOOT button (hold it 3 s for touch setup, as on the board) |
| W | the pal goes out on your desktop, or comes back in |
| P | how many go out together: one pal, two or three (the ones it lives with come along) |
| T | keep the window on top of the others |
| M | sounds on or off |
| S | save a screenshot to your Pictures folder |
| , (comma) | settings |
| 1 to 4 | window size |
| H | help |

There's also a tray menu (the pal's face near the clock): show the clock, the pal on the
desktop, always on top, sounds, settings, quit. On GNOME the tray needs the AppIndicator extension; the
bar and the keys do the same things. Starting the app a second time shows the clock of the one that's running.
While the on-screen keyboard is open (a pal's name, a note to send) the real keyboard types into it:
Enter saves or sends, Esc cancels, and the shortcut keys wait until it closes.

**New versions:** the app doesn't update itself, but it asks GitHub for the latest release a
minute after it starts and then once a day. When there's a newer one it shows one notification,
an item at the top of the tray menu that opens the release page, and a line with a download link
in settings (Messages and new versions). Untick "Tell me when a new version is out" there to stop
the daily check; "Check for a new version" still asks.

**The pal on your desktop:** it leaves its room and walks along the taskbar (the Dock on a Mac) and the
tops of your windows, the clock's too. It hops down from them, floats up on a balloon, goes along when you
move the window it's on, and falls when you close it. It looks around, waves, says things, and sleeps at
bedtime. The ones it lives with come out with it, each one its own little window: pick one, two or three
pals out together with P or in the tray menu. Whoever stays in keeps the clock company meanwhile.

| On the pal | Does |
| --- | --- |
| Click | pets it; pops its balloon; or, when it's carrying a letter, it brings that in |
| Drag | picks it up, to drop or throw somewhere else |
| Double-click | shows the clock |
| Right-click | sends it home |
| Mouse wheel | makes it bigger or smaller |

Close the clock and the pal stays, with no window. It hides while a game or a film fills the screen. In a
shared house there's still only one of it: call it from a board and it leaves the desktop.

The app asks the system where the other windows are, never what's in them. Windows, macOS, X11 and KDE
(through a small script in its window manager, removed when the pal comes in) tell it. Other Wayland
desktops, such as GNOME, only tell about X11 programs, so there it mostly keeps to the taskbar. On Linux
the app runs on X11 (XWayland under Wayland), since Wayland doesn't let an app place its own windows.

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

With a house code (Settings, **More than one Desk Pal**), the app shares a house with Desk Pals on the
same network: the pal can walk from a board to your computer and back ([how](../README.md#more-than-one-in-a-house)).
The first time, the computer may ask whether to let it through the firewall.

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
  The result is one `.exe` with nothing else to carry around (zlib and SDL are linked in).
- **Windows, from Fedora:** a container with the MinGW cross compiler does it without changing the
  computer: `podman run --rm --security-opt label=disable -v $PWD:/src -w /src
  registry.fedoraproject.org/fedora:43 bash -c "dnf install -y mingw64-gcc-c++ mingw64-zlib-static
  mingw64-winpthreads-static cmake make python3 && mingw64-cmake -S desktop -B build/win
  -DDESK_FETCH_SDL=ON && cmake --build build/win -j"`.
- **Browser:** with Emscripten, `emcmake cmake -S desktop -B build/web` and build. Serve
  `desk-pal.html`, `.js` and `.wasm` from any web server.

`desktop/stage.py` copies `src/` into the build folder before each build and makes the public
art pack, letters and pages there, so a board build's private files never get in.

A personal Windows build can update itself from your own update server, like the boards
(`selfupdate.cpp`, [ota/README.md](../ota/README.md)).

`-DDESK_RELEASES=owner/name` sets the GitHub repository the app checks for new versions (a fork's
own); an empty one turns the check off.

### Your own build

`-DDESK_PERSONAL=ON` builds with what the board's personal build uses: `src/secrets.h`,
`src/mine/`, your pets (`tools/mine/`) and your letters (`letters/letters.txt`). The update
server's address, token and key are left out, and so is the house code (type it in, in Settings).
It never checks for new versions, since a public release would replace your pals and letters with
the public ones. Give it to your own people only, and send them a new build when the letters
change. Use a build folder of its own:

```sh
cmake -S desktop -B build/personal -DDESK_PERSONAL=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build/personal -j
```

With the Fedora container above, also mount the private repo your profile links point into
(`tools/profile.py`'s default: add `-v $PWD/../cyd-gift-private:/cyd-gift-private:ro`).

## Screenshots without a window

```sh
./build/desktop/desk-pal --headless script.txt
```

The script is serial commands, one a line, plus:

| Line | Does |
| --- | --- |
| `wait MS` | runs that long (on a clock of its own: a script runs as fast as it can) |
| `real MS [SPEED]` | the same at the real clock's pace, or SPEED times that, for two copies that talk (`DESK_HOUSE_PORTS` in `houseudp_desk.cpp`) |
| `shot FILE.png [ZOOM]` | saves the screen |
| `frames PREFIX N MS [ZOOM]` | N screenshots MS apart, `PREFIX-000.png` on (for a GIF) |
| `touch X Y` / `release` | the finger down at a point, and up |
| `boot down` / `boot up` | the BOOT button |
| `key [shift] K` | a key on the real keyboard (`H`, `Space`, `Backspace`, `Return`), while the on-screen keyboard is open |

A headless run always starts at 2026-11-23 08:00 UTC, with the clock stopped between commands,
so a script gives the same pictures whenever it's run; `time` sets the date for a scene.
`tools/make_media.py` uses this to make the pictures in `docs/media/`.

## How it's put together

`desk.cpp` is the app: the window, the tray, sounds, notifications. `roam.cpp` is the pal on the desktop,
and `wins.cpp` finds the windows it can stand on. The
firmware's hardware libraries are replaced by small stand-ins in `shim/`: `TFT_eSPI` (the screen,
with the library's drawing and font code so the pixels match), `XPT2046_Touchscreen` (the mouse),
`Preferences` (a file), `WebServer` (the settings page, on this computer only), `HTTPClient`
(the computer's `curl`, for weather and messages), and the clock and time zones
(`shim/force.h`). `net_desk.cpp` and `netbg_desk.cpp` stand in for the Wi-Fi and background
network modules, and `houseudp_desk.cpp` for the link between screens; `net_desk.cpp` also has the new-version check. Firmware code that differs on the desktop is marked `#ifdef DESKTOP`.
