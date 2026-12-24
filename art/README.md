# Drawing a pal

`pal-template.aseprite` is where a hand-drawn pal starts. It opens in [Aseprite](https://www.aseprite.org)
(LibreSprite should work too, but it hasn't been tried).

## In Aseprite

The sprite is 32 x 38 pixels, one tag per animation (idle, walk, happy...), with the frames and
timing the other pals use. The layers, bottom to top:

- **reference**: Snowball the polar bear, faint. It's there to copy poses from and is never part
  of the pal.
- **pal**: draw here.
- **props**: the bowl, envelope, letter and game pad, where Snowball holds them. Move them into her
  hands, redraw them, or delete them.
- **anchors**: colored dots where the board puts things on her:
  - head top: hats and the umbrella
  - top-left pixel of each eye: glasses
  - neck: the scarf
  - right hand: a letter she's carrying around
  - between the hands: drinks

  Drag the dots to the right spots in the first idle frame. In any other frame, a missing dot
  copies the last frame's, so only move the dots where she moves.

Use palette colors 0 to 15 for the pal (0 is see-through), and change them to her colors. The
palette names say what each one is for. Colors 16 to 20 are only for the anchor dots.

You don't have to draw every animation. A missing one borrows a close one (no "party": it plays
"happy"), as long as there's an idle. A tag can have 1 to 9 frames, and each frame keeps its own
duration. "look" is different: the board picks one of its 9 frames by where she's looking, in this
order: ahead, up, up-right, right, down-right, down, down-left, left, up-left.

## Into the build

Save the file as `pals/<name>.aseprite` (in the public build) or `tools/mine/pals/<name>.aseprite`
(only in your own). Next to it goes `<name>.json`:

```json
{"name": "Cat", "nick": "Luna", "group": "Family", "person": false, "scarf": true,
 "lines": ["Hi!", "Snack time?"]}
```

- `person`: she gets a bento instead of kibble.
- `scarf`: the board may give her a scarf when it's cold.
- `lines`: things she says.

Check it, and see every animation laid out:

```sh
python3 -I -B tools/pal_art.py check tools/mine/pals/luna.aseprite
python3 -I -B tools/pal_art.py check tools/mine/pals/luna.aseprite --preview luna.png
```

The next `pio run` puts her in the pack.

To make the template again, or to start from a code-drawn pal instead of a blank one:

```sh
python3 -I -B tools/pal_art.py template art/pal-template.aseprite
python3 -I -B tools/pal_art.py template capy.aseprite --from capybara
```

# Drawing hats, food and decorations

Everything the pals wear, eat and decorate with can be redrawn too. Get them all as Aseprite files,
with a list of what each one is (`props.txt`):

```sh
python3 -I -B tools/prop_art.py export my-props
python3 -I -B tools/prop_art.py export my-props --mine    # with your own pack's versions
```

Each file has three layers:

- **reference**: the original, hidden. Turn it on to compare.
- **prop**: draw here.
- **anchor**: one dot in the last palette color. It marks the pixel the board lines up with the
  spot the thing goes: the top of a pal's head for a hat, the table top for a dish. Move it if
  your drawing sits differently.

Use the palette's colors only (color 0 is see-through). They are shared by every prop, so changing
a palette color in the file changes nothing on the board. The canvas has room to draw a bit bigger,
and you can make it bigger still; only the drawn part counts. A weather icon stays within 12 x 12.

A drawn prop replaces the app's one with the same file name. Put it in `props/<name>.aseprite` (in
the public build) or `tools/mine/props/<name>.aseprite` (only in your own), and check it:

```sh
python3 -I -B tools/prop_art.py check tools/mine/props/d_pizza.aseprite
python3 -I -B tools/prop_art.py check tools/mine/props/d_pizza.aseprite --preview pizza.png
```

The next `pio run` puts it in the pack. New things (a dish the menu doesn't have yet) need a line
of code as well: these files only change how the existing ones look.

# Drawing the rooms

The five rooms (living, bedroom, dining, game, kitchen) can be redrawn as well. Get them as Aseprite files,
with notes (`rooms.txt`):

```sh
python3 -I -B tools/room_art.py export my-rooms
```

A room is 160 x 120 pixels; the board shows each pixel as 2 x 2. It has 15 colors of its own:

- Palette entries **1 to 15** are the room by day. Draw with these.
- Entry **0** (erase) is the window: the sky, the skyline and the weather show through it.
- Entries **16 to 31** are the same 15 colors after dark, in the same order. The board fades from
  one set to the other in the evening.
- Entry **13** is lamp light: it stays bright after dark.

Change any of the colors, by day and after dark: a drawn room brings its own. What the board puts
in stays where it is: the pet beds, the game room's screen, the table at meals, the bowl and the
can, and holiday decorations (`rooms.txt` has where). The pals walk along the bottom, and the clock
is drawn over the top half.

Put it in `rooms/<name>.aseprite` (in the public build) or `tools/mine/rooms/<name>.aseprite` (only
in your own), and check it:

```sh
python3 -I -B tools/room_art.py check tools/mine/rooms/bedroom.aseprite
python3 -I -B tools/room_art.py check tools/mine/rooms/bedroom.aseprite --preview bedroom.png
```

The next `pio run` puts it in the pack. A board needs this version of the app or a later one to
show a redrawn room's own colors.

# Adding a new dish, drink or hat

Something the app doesn't have yet needs no code either. Start one from a copy of the app's:

```sh
python3 -I -B tools/prop_art.py new dish pho tools/mine/extras
python3 -I -B tools/prop_art.py new drink matcha tools/mine/extras
python3 -I -B tools/prop_art.py new hat beret tools/mine/extras
```

That makes `pho.aseprite` (draw over it; the anchor dot is already where a dish's goes) and
`pho.json`:

```json
{"kind": "dish", "label": "Pho", "name": "pho", "tags": ["hot"]}
```

- `label`: its name on the menu, or in Dress up for a hat (19 letters at most).
- `name`: how a pal says it ("Mmm, pho!").
- `tags`: any of `mexican`, `indian`, `cold`, `hot`, `fizzy`. Pals crave hot things on cold days,
  cold ones on hot days, and a holiday's food on that holiday.

Files in `extras/` go in the public build, those in `tools/mine/extras/` only in yours. Dishes and
drinks show up on the menu after the app's own, and hats at the end of the Hat list in Dress up. A
pack takes 24 of these. A menu with more than twelve gets a More button.
