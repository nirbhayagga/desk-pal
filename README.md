# Desk Pal

A desk clock with pixel pals, for the ESP32 "Cheap Yellow Display" (ESP32-2432S028R), a small
2.8-inch touch screen board. The pals live under the clock: they wander around, eat, nap at
night, dress for the weather and the holidays, and bring letters on the days they're meant for.
Behind them is a city skyline that follows the time of day and the weather.

It started as a gift. This is the public version: the same firmware, with example pals and
letters in place of personal ones.

<p align="center"><img src="docs/media/newyear.gif" width="480" alt="The clock at midnight on New Year's, with fireworks, party hats and all the pals out"></p>

| | | |
| :---: | :---: | :---: |
| <img src="docs/media/day.png" width="260" alt="Afternoon clock with sun, weather and a polar bear pal"> | <img src="docs/media/sunset.png" width="260" alt="Clock at sunset with a dinosaur pal"> | <img src="docs/media/night.png" width="260" alt="Clock at night with stars and a raccoon pal"> |
| Day | Sunset | Night |
| <img src="docs/media/rain.png" width="260" alt="Rainy afternoon, the monkey pal under an umbrella"> | <img src="docs/media/christmas.png" width="260" alt="Christmas Eve with a tree, gifts and a Santa hat"> | <img src="docs/media/halloween.png" width="260" alt="Halloween night with a pumpkin and a witch hat"> |
| Rain | Christmas Eve | Halloween |
| <img src="docs/media/menu.png" width="260" alt="The menu: food, drinks, dress up, rename, letters, slots, settings"> | <img src="docs/media/dress-up.png" width="260" alt="Choosing a pal's hat, scarf and shades"> | <img src="docs/media/rename.png" width="260" alt="Renaming a pal with the on-screen keyboard"> |
| Menu | Dress up | Rename |

## What it does

- **Clock** for any time zone, set over the internet, with daylight saving.
- **Weather** from [Open-Meteo](https://open-meteo.com): now, today's high and low and the chance
  of rain, and tomorrow's at night. Rain gets umbrellas, cold gets scarves.
- **Eight pals** (Snowball, Pepper, Bandit, Mango, Mochi, Jackpot, Biscuit, Fuzz). Feed them, give
  them drinks, dress them up, rename them; hold the clock to switch who's out.
- **Nineteen skylines and two getaways:** Las Vegas, New York, Los Angeles, San Francisco, Chicago, Houston,
  Seattle, Tokyo, Kyoto, Agra, New Delhi, Mexico City, Paris, London, Dubai, Sydney, Rome, Cairo and Rio de Janeiro, plus a beach and a cabin in the snow.
- **Holidays:** Halloween and Christmas all month, New Year's Eve fireworks at midnight,
  Valentine's Day, St. Patrick's Day, Easter, the 4th of July, Thanksgiving and Lunar New Year,
  plus optional Catholic, Mexican and Indian calendars.
- **Dates that matter:** a days-together counter, a birthday and an anniversary (with a
  countdown the week before), and a countdown to any date.
- **Letters and messages:** letters arrive on their dates, and messages sent from a phone
  through [ntfy](https://ntfy.sh) come in the same way, with a button to send a heart or a note back
  (Letters, Send: a heart, a note typed on the screen's keyboard, or one from a short list set
  by `QUICK_NOTES` in `src/defaults.h`).
- **A slot machine**, auto-brightness from the board's light sensor, and a double tap on the
  clock to turn the screen off.
- **Nicknames:** the pals use her name now and then, taking turns with her nicknames, or each pal
  sticks to its own.
- **A glow on the wall** from the light on the back, in a color you pick, and in a holiday's colors
  on that holiday. The picture can also be turned upside down, for a board that stands the other way up.
- **Reminders and alarms:** a pal says it at the time; an alarm rings until you touch the screen (tap to
  snooze, hold for off).
- **Sounds,** with a small speaker in the board's speaker plug: letters, hearts, wins, and each pal's own chirp.
- **Two or three who live together:** pick who a pal lives with on the phone page, and they are all out at the same time.
  They share meals, sleep side by side, and now and then hug, play or talk.
- **More than one in a house:** up to four on the same Wi-Fi (the computer app counts) with the same
  house code show different rooms of one house. One pal walks between them, or each has its own and
  they visit each other. Settings, letters, reminders, alarms and turning the screen off can be shared
  too, each with its own switch ([below](#more-than-one-in-a-house)).
- **Setup from a phone:** the board makes its own Wi-Fi network and shows a QR code; the page
  it opens sets up Wi-Fi, the city, names and dates.
- **Signed updates over Wi-Fi** with automatic rollback ([ota/](ota/README.md)).
- **On a computer too:** a desktop app for Windows, macOS and Linux (Intel and ARM), and a
  browser version, running the same firmware ([desktop/](desktop/README.md)). There, a pal can
  also leave its window and walk around your desktop, on the taskbar and on top of other windows.

## Getting it onto a board

You need an ESP32-2432S028R and a USB cable. The 2.8-inch ESP32-32E display (LCDWiki E32R28T, often
sold with an acrylic case) works too, built with `BOARD_E32` set (`src/defaults.h`): it has no light
sensor, so its brightness setting has Normal in place of Auto. The web flasher installs the
ESP32-2432S028R build.

**From the browser:** open [deskpal.nirbhay.dev](https://deskpal.nirbhay.dev) in Chrome or Edge on a
computer, plug in the board and press Install. Then tap the four targets on the screen (touch
setup) and scan the QR code with your phone.

**From source,** with [PlatformIO](https://platformio.org):

```sh
pio run -e public -t upload
```

The public build never reads personal files. The web flasher installs the same build, plus
nightly signed updates from the site (`env:site`, [ota/](ota/README.md)); builds from source
never update themselves.

## More than one in a house

On the phone page of the first one, open **More than one Desk Pal**, tap **Make one** for a house code
and save. Put the same code in the others, on the same Wi-Fi. The first one keeps its settings and the
others take them; after that, the newest change wins on all of them.

- **Pals:** one who walks between them, one each who visit each other, or separate. Tap an empty room
  to call the pal over. Double-tap at the edge toward another screen to send it there; at an edge with
  nothing next to it, to go through the rooms.
- **The ones who live together** walk over together. With one pal each, they can also be on different screens, and visit.
- **Rooms:** each has its own Room setting. On Auto or Shuffle, no two show the same room.
- **Where it stands:** they line up from the left in the order they joined, or pick each one's place, so
  the pal walks out on the right side.
- If one is off or away, the others carry on without it, and one of them has the pal.

They talk straight to each other over the home network (UDP port 47325), locked with the code
(`src/seal.h`, `src/house.h`); nothing goes over the internet. A guest network often keeps its devices
apart: put them all on the normal one.

## Making it your own

The personal build (`pio run -e app -t upload`) adds things that stay out of this repository:

- `src/secrets.h`, copied from `src/secrets.h.example`: names, dates, city, favorite drinks,
  message topics and the update server.
- `letters/letters.txt`: your own letters (format in `tools/make_letters.py`, example in
  `letters/example.txt`).
- Your own pals, drawn from the Aseprite template ([art/](art/README.md)) into `tools/mine/pals/`.

`tools/profile.py` keeps those files in a separate private repository, one profile per board.

## The repository

| Folder | What's in it |
| --- | --- |
| `src/` | The firmware |
| `page/` | The phone setup page, built into the firmware |
| `tools/` | Build helpers: the art pack, letters, the web flasher, screenshots, update publishing, and `cyd.py` for testing a board over USB |
| `art/` | The template for drawing a pal |
| `letters/` | The holiday letters every build has, and an example |
| `desktop/` | The desktop and browser app |
| `web/` | The web flasher page |
| `ota/` | The update server (a Cloudflare Worker) |
| `docs/media/` | These screenshots, made by `tools/make_media.py` |

## License

MIT, see [LICENSE](LICENSE). Desk Pal is built with TFT_eSPI, XPT2046_Touchscreen, ArduinoJson,
the ESP32 Arduino core, SDL and others, under their own licenses: see
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Weather data by
[Open-Meteo](https://open-meteo.com) (CC BY 4.0).
