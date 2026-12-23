"""Rooms (the backgrounds indoors) drawn by hand, in Aseprite.

    python3 -I -B tools/room_art.py export DIR            every room as DIR/<room>.aseprite, and DIR/rooms.txt
    python3 -I -B tools/room_art.py export DIR --mine     the same, with your own pack's versions
    python3 -I -B tools/room_art.py check FILE            is it ready for the build?
    python3 -I -B tools/room_art.py check FILE --preview OUT.png    by day and by night

A room is 160 x 120 pixels (the board shows each one as 2 x 2) in 15 colors, palette entries 1 to
15. Entry 0 is see-through: the sky, the skyline and the weather show there, so that's the window.
Entries 16 to 31 are the same 15 colors after dark; the board fades from one set to the other.
Change any of them: a room brings its own colors.

A drawn room takes the place of the app's one of the same name (living, bedroom, dining, game, kitchen):
rooms/<name>.aseprite (in the public build) or tools/mine/rooms/<name>.aseprite (only in yours).
The next build puts it in the pack (make_pixel_pets.py pack).
"""
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import aseprite  # noqa: E402

USES = ["the window: see-through", "wall", "wall pattern", "trim", "window frame", "curtain", "curtain shade", "floor",
        "floor shade", "rug", "rug pattern", "wood", "wood shade", "lamp: glows after dark", "plant", "accent"]
NOTES = """What each file is: the living room, the bedroom, the dining room, the game room and the kitchen.
Keep the file names and the size (160 x 120).

Good to know
  - Palette colors 1 to 15 are the room by day, 16 to 31 the same ones after dark, in the same order.
    Draw with 1 to 15 only. Change any color you like, in both sets.
  - Color 0 (erase) is the window: the sky and the city show through it.
  - Color 13 is lamp light: it stays bright after dark, and the light on the wall is around the lamp.
  - The pals walk along the bottom. The floor starts at row 113, and the clock and date are drawn
    over the top half, so keep the middle of the room calm enough to read them.
  - Some things are put in by the board and stay where they are: the pet beds in the bedroom (their
    middles at x 102, 64 and 26, on the floor), the game screen in the game room (x 54 to 94, y 74 to
    97), the table at meals, the bowl and the can on the right, and holiday decorations.
  - The "reference" layer is the original, hidden. Turn it on to compare.
"""


def current(M):
    """room -> (rows of classes, glass, lamp, screen or None, day colors, night colors)"""
    out = {}
    for name, fn in M.ROOMS.items():
        f, glass, lamp, *scr = fn()
        day, night = M.ROOM_PALS[name]
        out[name] = ([list(r) for r in f.px], tuple(glass), tuple(lamp), tuple(scr[0]) if scr else None, list(day), list(night))
    return out


def export(out: Path, M):
    out.mkdir(parents=True, exist_ok=True)
    for name, (rows, glass, lamp, scr, day, night) in current(M).items():
        s = aseprite.Sprite(M.ROOM_W, M.ROOM_H)
        s.palette = [(0, 0, 0, 0, USES[0])] + [(*day[i], 255, USES[i]) for i in range(1, 16)]
        s.palette += [(*night[i], 255, "after dark: " + USES[i].split(":")[0]) for i in range(16)]
        px = [v for r in rows for v in r]
        s.layers = [aseprite.Layer("reference: the original", aseprite.EDITABLE | aseprite.REFERENCE, opacity=255), aseprite.Layer("room")]
        s.cels = {(0, 0): (0, 0, M.ROOM_W, M.ROOM_H, list(px)), (1, 0): (0, 0, M.ROOM_W, M.ROOM_H, px)}
        s.durations = [100]
        aseprite.write(out / f"{name}.aseprite", s)
    (out / "rooms.txt").write_text(NOTES)
    print(f"{out}: {len(M.ROOMS)} rooms, and rooms.txt")


def load(path: Path, name, M):
    """((rows, glass, lamp, screen, day, night), problems, notes)"""
    try:
        s = aseprite.read(path)
    except (OSError, ValueError, IndexError, struct.error) as e:
        return None, [str(e)], []
    W, H = M.ROOM_W, M.ROOM_H
    if (s.w, s.h) != (W, H):
        return None, [f"the picture is {s.w} x {s.h}; a room is {W} x {H}"], []
    rows0, glass0, lamp0, scr, day0, night0 = current(M)[name]
    notes, problems = [], []
    pal = [tuple(e[:3]) for e in s.palette]
    day = [(0, 0, 0)] + [pal[i] if i < len(pal) else day0[i] for i in range(1, 16)]
    if len(pal) >= 32:
        night = [(0, 0, 0)] + [pal[16 + i] for i in range(1, 16)]
    else:  # no colors for after dark: the day's, dimmed toward night blue; lamp light stays
        night = [(0, 0, 0)] + [day[i] if i == M.R_LAMP else tuple((c * 2 + n * 3) // 5 for c, n in zip(day[i], (20, 18, 50))) for i in range(1, 16)]
        notes.append("the palette has no colors for after dark (16 to 31): the day's are dimmed")
    by_rgb = {}
    for i in range(1, 16):
        by_rgb.setdefault(day[i], i)
    rows, bad = [[0] * W for _ in range(H)], None
    for li, L in enumerate(s.layers):
        low = L.name.lower()
        if L.kind != 0 or L.reference or not s.shown(li) or low.startswith(("reference", "guide")):
            continue
        for y in range(H):
            for x in range(W):
                v = s.cel_pixel(li, 0, x, y)
                if v is None:
                    continue
                k = (v if v < 16 else v - 16 if v < 32 else -1) if s.depth == 8 else by_rgb.get(tuple(v[:3]), -1)
                if k < 0:
                    bad = bad or (x, y)
                else:
                    rows[y][x] = k
    if bad:
        problems.append(f"the pixel at x {bad[0]}, y {bad[1]} has a color that isn't one of the room's 15: pick it from the palette")
        return None, problems, notes
    clear = [(x, y) for y in range(H) for x in range(W) if rows[y][x] == 0]
    if clear:
        glass = (min(x for x, _ in clear), min(y for _, y in clear), max(x for x, _ in clear), max(y for _, y in clear))
    else:
        glass = glass0
        notes.append("there's no window (nothing see-through): the room has no view")
    lamps = [(x, y) for y in range(H) for x in range(W) if rows[y][x] == M.R_LAMP]
    lamp = lamp0
    near = lambda pts: any(abs(x - lamp0[0]) <= 8 and abs(y - lamp0[1]) <= 8 for x, y in pts)
    was = [(x, y) for y in range(H) for x in range(W) if rows0[y][x] == M.R_LAMP]
    if lamps and near(was) and not near(lamps):  # the lamp moved: its light goes along
        cx, cy = sum(x for x, _ in lamps) / len(lamps), sum(y for _, y in lamps) / len(lamps)
        lamp = min(lamps, key=lambda p: (p[0] - cx) ** 2 + (p[1] - cy) ** 2)
        notes.append(f"the lamp light is around x {lamp[0]}, y {lamp[1]} now")
    return (rows, glass, lamp, scr, day, night), problems, notes


def use(folder: Path, M):
    """Every drawn room in the folder takes the place of M's; exits with what's wrong."""
    for path in sorted(folder.glob("*.ase*")) if folder.is_dir() else []:
        name = path.stem
        if name not in M.ROOMS:
            sys.exit(f"{path}: there's no room called {name!r}. The names: {' '.join(M.ROOMS)}")
        room, problems, notes = load(path, name, M)
        for n in notes:
            print(f"  {path.name}: {n}")
        if problems:
            sys.exit(f"{path} can't go in the pack:\n  " + "\n  ".join(problems))
        rows, glass, lamp, scr, day, night = room

        def fn(rows=rows, glass=glass, lamp=lamp, scr=scr):
            f = M.Frame(M.ROOM_W, M.ROOM_H)
            f.px = [list(r) for r in rows]
            return (f, glass, lamp, scr) if scr else (f, glass, lamp)
        M.ROOMS[name] = fn
        M.ROOM_PALS[name] = (day, night)
        print(f"drawn room {name}")


def preview(room, out: Path, scale=3):
    import prop_art
    rows, glass, lamp, scr, day, night = room
    W, H = len(rows[0]), len(rows)
    img = bytearray(W * scale * 2 * H * scale * 3)
    for half, (cols, sky) in enumerate(((day, (110, 160, 230)), (night, (30, 26, 70)))):
        for y, row in enumerate(rows):
            for x, v in enumerate(row):
                c = bytes(cols[v] if v else sky)
                for dy in range(scale):
                    o = ((y * scale + dy) * W * scale * 2 + (half * W + x) * scale) * 3
                    img[o:o + 3 * scale] = c * scale
    prop_art.png(out, W * scale * 2, H * scale, img)
    print(f"{out}: by day, and after dark (without the view or the lamp's glow)")


if __name__ == "__main__":
    a = [x for x in sys.argv[1:] if x != "--mine"]
    import make_pixel_pets as M
    if "--mine" in sys.argv:
        if not M.use_mine():
            sys.exit("no tools/mine/pets_mine.py")
        use(Path(__file__).resolve().parent / "mine" / "rooms", M)
    if len(a) >= 2 and a[0] == "export":
        export(Path(a[1]), M)
    elif len(a) >= 2 and a[0] == "check":
        p = Path(a[1])
        if p.stem not in M.ROOMS:
            sys.exit(f"{p}: there's no room called {p.stem!r}. The names: {' '.join(M.ROOMS)}")
        room, problems, notes = load(p, p.stem, M)
        for n in notes:
            print(" ", n)
        if problems:
            sys.exit(f"{p} can't go in the pack:\n  " + "\n  ".join(problems))
        if "--preview" in a:
            preview(room, Path(a[a.index("--preview") + 1]))
        else:
            print(f"{p}: fine")
    else:
        sys.exit(__doc__)
