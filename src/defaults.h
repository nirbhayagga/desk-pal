// What a build starts with. Everything here can be changed later on the device (Settings, or
// the phone page), and what she sets there wins. src/secrets.h (private, in .gitignore, optional)
// can #define any of these first; a public build (-D PUBLIC_BUILD) never reads it.
#pragma once
#if !defined(PUBLIC_BUILD) && __has_include("secrets.h")
#include "secrets.h"
#define PERSONAL_BUILD 1
#else
#define PERSONAL_BUILD 0
#endif
#ifdef SITE_BUILD  // the web flasher's build (platformio.ini env:site): updates from the site
#if !__has_include("site_ota.h")
#error "env:site needs src/site_ota.h, which tools/pio_prebuild.py writes"
#endif
#include "site_ota.h"
#endif

// The board. 0: the original Cheap Yellow Display (ESP32-2432S028R). 1: the 2.8-inch ESP32-32E
// display (LCDWiki E32R28T): the same screen and touch pins, but its red LED is on GPIO 22 instead
// of 4, it has no light sensor (GPIO 34 reads its battery), and GPIO 4 switches its speaker
// amplifier. Set it in the profile of the board it's on (secrets.h), so that profile's builds and
// updates are made for it, or with -D BOARD_E32=1 in platformio.ini.
#ifndef BOARD_E32
#define BOARD_E32 0
#endif
#define HAS_LIGHT_SENSOR (!BOARD_E32)
// Some boards come without the light on the back: 0 takes the glow off the phone page.
#ifndef HAS_BACK_LIGHT
#define HAS_BACK_LIGHT 1
#endif

#ifndef DEVICE_NAME
#define DEVICE_NAME "Desk-Pal"  // the name of its setup hotspot
#endif
#ifndef HER_NAME
#define HER_NAME ""  // for greetings and the birthday card
#endif
#ifndef HER_NICKNAMES
#define HER_NICKNAMES ""  // "Sunny, Bug": the pals take turns with these and her name
#endif
#ifndef TOGETHER_SINCE
#define TOGETHER_SINCE ""  // YYYY-MM-DD: the days-together count, the anniversary card ("" hides both)
#endif
#ifndef BIRTHDAY
#define BIRTHDAY ""  // MM-DD: the birthday card, cake and party hat
#endif
#ifndef COUNTDOWN_DATE
#define COUNTDOWN_DATE ""  // YYYY-MM-DD: "12 days until <name>" ("" hides it)
#endif
#ifndef COUNTDOWN_NAME
#define COUNTDOWN_NAME ""
#endif
#ifndef TZ_POSIX
#define TZ_POSIX "PST8PDT,M3.2.0,M11.1.0"  // Pacific time; the phone page sets the phone's own zone
#endif
#ifndef WEATHER_LAT
#define WEATHER_LAT ""  // "" = no weather until a city is set
#endif
#ifndef WEATHER_LON
#define WEATHER_LON ""
#endif
#ifndef PLACE_NAME
#define PLACE_NAME ""  // shown on the phone page
#endif
#ifndef USE_FAHRENHEIT
#define USE_FAHRENHEIT 1
#endif
#ifndef USE_24_HOUR
#define USE_24_HOUR 0  // 1: 18:30 instead of 6:30 PM
#endif
#ifndef SLEEP_HOUR
#define SLEEP_HOUR 23
#endif
#ifndef WAKE_HOUR
#define WAKE_HOUR 7
#endif
#ifndef NIGHT_BRIGHTNESS
#define NIGHT_BRIGHTNESS 40  // 0-255 when the night setting is "Dim"
#endif
// Holiday groups beyond the US ones (1 = on); she can switch them on the phone page.
#ifndef HOLIDAYS_CATHOLIC
#define HOLIDAYS_CATHOLIC PERSONAL_BUILD
#endif
#ifndef HOLIDAYS_MEXICAN
#define HOLIDAYS_MEXICAN PERSONAL_BUILD
#endif
#ifndef HOLIDAYS_INDIAN
#define HOLIDAYS_INDIAN PERSONAL_BUILD
#endif
#ifndef BUBBLE_LANGUAGES
#define BUBBLE_LANGUAGES (PERSONAL_BUILD ? 2 : 1)  // 1: English, 2: English with Spanish and Hindi
#endif
// How often each shows up when bubbles are mixed: 0 never, 1 only on its holidays (Mexican or
// Indian, when that group is on), 2 sometimes (1 in 10), 3 often (1 in 5). On its holidays it
// comes up more either way.
#ifndef BUBBLES_SPANISH
#define BUBBLES_SPANISH 3
#endif
#ifndef BUBBLES_HINDI
#define BUBBLES_HINDI 2
#endif
// The skyline: "" picks the nearest city in the asset pack to the weather's place (Las Vegas
// when none is close), or name one: "Las Vegas" (built in), "Tokyo", "Kyoto", "Paris"...
#ifndef SKYLINE_CITY
#define SKYLINE_CITY ""
#endif
// Which pets live on this board (hold the clock to switch between them) and which drop by as
// friends: pet names or groups from the asset pack, comma-separated ("Originals, Mochi, Pepper").
// Empty means all of them. Both can be changed on the phone page.
#ifndef PETS_HOME
#define PETS_HOME ""
#endif
#ifndef PETS_VISIT
#define PETS_VISIT ""
#endif
// Drinks by name (set your favorites in secrets.h); SODA_CAP starts a sentence.
#ifndef SODA
#define SODA "soda"
#define SODA_CAP "Soda"
#endif
#ifndef COLA
#define COLA "cola"
#define COLA_CAP "Cola"
#endif
// Now and then a pet craves a dish or a drink (no harm if she doesn't notice).
#ifndef CRAVINGS
#define CRAVINGS 1
#endif
// The picture upside down, for a board that stands the other way up (its USB port on the other
// side); she can switch it on the phone page.
#ifndef SCREEN_FLIP
#define SCREEN_FLIP 0
#endif
// The light on the back glows softly by day: 0 off, 1 pink, 2 warm, 3 blue, 4 purple, 5 rainbow;
// with GLOW_HOLIDAYS, in a holiday's colors on that holiday. She can switch both on the phone page.
#ifndef GLOW
#define GLOW 0
#endif
#ifndef GLOW_HOLIDAYS
#define GLOW_HOLIDAYS 1
#endif
// A speaker is in the board's speaker plug (the board can't tell by itself; she can say so on the
// phone page), and how loud: 0 no sounds, 1 quiet, 2 normal, 3 loud.
#ifndef SPEAKER
#define SPEAKER 0
#endif
#ifndef SOUNDS
#define SOUNDS 2
#endif
// Several in one house (house.h): give them the same code, 8 to 20 letters and numbers, and they
// find each other on the Wi-Fi. HOUSE_PALS: 0 one pal who walks between them, 1 one each, 2 separate.
// She can change all of it on the phone page.
#ifndef HOUSE_CODE
#define HOUSE_CODE ""
#endif
#ifndef HOUSE_PALS
#define HOUSE_PALS 0
#endif
// Messages (ntfy): "" leaves them off. A long random topic acts as a password on a shared server.
#ifndef NTFY_SERVER
#define NTFY_SERVER ""  // e.g. "https://ntfy.sh" or your own
#endif
#ifndef NTFY_TOPIC
#define NTFY_TOPIC ""  // messages to her
#endif
#ifndef NTFY_REPLY_TOPIC
#define NTFY_REPLY_TOPIC ""  // hearts back from her
#endif
// The short notes she can send back from the board (Letters, Send), after "A heart" and "Write a
// note" (the keyboard). They go to the reply topic. Plain ASCII, at most 25 letters each (one row
// of the screen). Six fill the second page.
#ifndef QUICK_NOTES
#define QUICK_NOTES "Thinking of you", "Good morning!", "Good night!", "Miss you", "Call me?", "Love you"
#endif
#ifndef NTFY_TOKEN
#define NTFY_TOKEN ""  // an access token, for a server with logins
#endif
// Updates over Wi-Fi: "" leaves them off (see ota/README.md).
#ifndef OTA_URL
#define OTA_URL ""  // e.g. "https://cyd-ota.example.workers.dev"
#endif
#ifndef OTA_TOKEN
#define OTA_TOKEN ""  // this device's key for the update server
#endif
#ifndef OTA_CHANNEL
#define OTA_CHANNEL "main"  // the update server folder this board follows; a manifest for another is refused
#endif
#ifndef OTA_PUBKEY
#define OTA_PUBKEY ""  // the PEM public key manifests are signed with (tools/ota_publish.py keygen); "": no updates
#endif
