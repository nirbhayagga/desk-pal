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
