"""Pals drawn by hand in Aseprite, for when code-drawn ones (make_pixel_pets.py) won't do.

    python3 -I -B tools/pal_art.py template art/pal-template.aseprite [--from capybara]
    python3 -I -B tools/pal_art.py check pals/luna.aseprite [--preview luna.png]

The template is a 32x38 indexed sprite with a tag per animation (idle, walk, happy...), each with
the frames and timing the code-drawn pals use. Its layers, bottom to top:

  reference      Snowball, faint, in every frame (a reference layer: never part of the pal)
  pal            where she draws (with --from, a code-drawn pal to start from instead)
  props          the bowl, envelope, letter and game pad where Snowball holds them: move them
                 into her hands, or redraw them
  anchors        one dot each where the board hangs things: head top (hats, the umbrella), the
                 top-left pixel of each eye (glasses), neck (scarf), right hand (a letter she's
                 holding) and between the hands (drinks). They use palette colors 16-20.

Everything visible except the reference and anchors layers is the pal, in palette colors 0-15
(0 is see-through). Change those 16 colors to hers: the palette names say what each is for. A
tag can have 1 to 9 frames, each with its own time. A missing animation uses a close one (no
"party": "happy"), as long as there's an idle; check says which. "look" is different: its frames
aren't played in turn, the board picks one by where she's looking: ahead, up, up-right, right,
down-right, down, down-left, left, up-left.

Where finished pals go: pals/<key>.aseprite (in the public build) or tools/mine/pals/<key>.aseprite
(only in yours), with pals/<key>.json beside it:

    {"name": "Cat", "nick": "Luna", "group": "Family", "person": false, "scarf": true,
     "lines": ["Hi!", "Snack time?"]}

The next build puts it in the pack (make_pixel_pets.py pack). "person" gets a bento instead of
kibble; "scarf" lets the board give her a scarf when it's cold.
"""
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import aseprite  # noqa: E402

SLOTS = ["transparent", "outline", "body", "body shade", "body light", "inner (ears, belly)", "dark (nose, paws)",
         "eyes", "white (eye shine)", "blush", "paper shade", "red", "accent (scarf, clothes)", "accent shade",
         "bowl", "food"]
MARKERS = [  # palette index, color, name
    (16, (0, 255, 255), "anchor: head top (hats)"),
    (17, (255, 255, 0), "anchor: top-left of each eye (glasses)"),
    (18, (0, 255, 0), "anchor: neck (scarf)"),
    (19, (255, 0, 255), "anchor: right hand (a letter)"),
    (20, (255, 128, 0), "anchor: between the hands (drinks)"),
]
# A missing animation plays this one instead (and so on down the line).
STAND_IN = {"walk": "idle", "happy": "idle", "petted": "happy", "wave": "happy", "sleep": "idle", "wake": "idle",
            "eat": "idle", "carry": "walk", "read": "idle", "love": "petted", "shiver": "idle", "sad": "idle",
            "party": "happy", "win": "happy", "look": "idle", "drink": "idle", "dine": "eat", "game": "idle"}


def template(out: Path, base_key="polar_bear", from_key=None):
    import make_pixel_pets as M
    base = M.SPECIES[base_key]
    start = M.SPECIES[from_key] if from_key else None
    s = aseprite.Sprite(M.W, M.H)
    pal = M.palette(start or base)
    s.palette = [(0, 0, 0, 0, SLOTS[0])] + [(*pal[i], 255, SLOTS[i]) for i in range(1, 16)]
    s.palette += [(*rgb, 255, name) for _, rgb, name in MARKERS]
    REF, PAL, PROPS, ANCH = range(4)
    s.layers = [aseprite.Layer(f"reference: {base['nick']}", aseprite.VISIBLE | aseprite.REFERENCE, opacity=70),
                aseprite.Layer("pal"), aseprite.Layer("props"), aseprite.Layer("anchors")]
    anims, f, clashes = M.animations(base), 0, 0
    for act in M.ACTS:
        first = f
        for pose, ms in anims[act]:
            ref = M.draw_pet(base, pose)
            bare = {k: v for k, v in pose.items() if k != "prop"}
            plain = M.draw_pet(base, bare)
            flat = lambda fr: [v for row in fr.px for v in row]
            r, p = flat(ref), flat(plain)
            s.cels[(REF, f)] = (0, 0, M.W, M.H, r)
            props = [a if a != b and a else 0 for a, b in zip(r, p)]
            if any(props):
                s.cels[(PROPS, f)] = (0, 0, M.W, M.H, props)
            if start:
                fr = M.draw_pet(start, bare)
                s.cels[(PAL, f)] = (0, 0, M.W, M.H, flat(fr))
                anch = fr.anch
            else:
                anch = ref.anch
            hx, top, el, er, ey, nx, ny, hrx, hry, mx, my = anch
            dots = [0] * (M.W * M.H)
            for (x, y), idx in [((hx, top), 16), ((el, ey), 17), ((er, ey), 17), ((nx, ny), 18), ((hrx, hry), 19), ((mx, my), 20)]:
                if 0 <= x < M.W and 0 <= y < M.H:
                    clashes += dots[y * M.W + x] != 0
                    dots[y * M.W + x] = idx
            s.cels[(ANCH, f)] = (0, 0, M.W, M.H, dots)
            s.durations.append(ms or 100)  # look's frames are picked by direction, not played
            f += 1
        s.tags.append((act, first, f - 1))
    out.parent.mkdir(parents=True, exist_ok=True)
    aseprite.write(out, s)
    print(f"{out}: {f} frames, {len(s.tags)} tags" + (f", starting from {start['nick']}" if start else "")
          + (f" ({clashes} anchor dots share a pixel)" if clashes else ""))


def load(path: Path, acts, w, h):
    """(frames as packed 4-bit bytes, anchors, (first, count, ms) per act, 16 colors, problems, notes)
    in the order of acts, as pet_frames() in make_pixel_pets.py returns them."""
    problems, notes = [], []
    try:
        s = aseprite.read(path)
    except (OSError, ValueError, IndexError) as e:
        return None, None, None, None, [str(e)], notes
    if (s.w, s.h) != (w, h):
        problems.append(f"the sprite is {s.w}x{s.h}; it has to be {w}x{h} (start from the template)")
        return None, None, None, None, problems, notes
    pal = [tuple(e[:3]) for e in s.palette[:16]] + [(0, 0, 0)] * (16 - min(16, len(s.palette)))
    by_rgb = {}
    for i, e in enumerate(s.palette[:21]):
        by_rgb.setdefault(tuple(e[:3]), i)

    def index(v):
        return v if s.depth == 8 else by_rgb.get(tuple(v[:3]), -1)

    art, anchor_layers = [], []
    for i, L in enumerate(s.layers):
        name = L.name.lower()
        if L.kind != 0 or L.reference or not s.shown(i) or name.startswith(("reference", "guide")):
            continue
        (anchor_layers if name.startswith("anchor") else art).append(i)

    def frame_px(f):
        px, bad = [0] * (w * h), None
        for li in art:
            for y in range(h):
                for x in range(w):
                    v = s.cel_pixel(li, f, x, y)
                    if v is None:
                        continue
                    k = index(v)
                    if not 0 <= k < 16:
                        bad = bad or (x, y, k)
                        continue
                    if k:
                        px[y * w + x] = k
        return px, bad

    def frame_dots(f):
        dots = {}
        for li in anchor_layers:
            for y in range(h):
                for x in range(w):
                    v = s.cel_pixel(li, f, x, y)
                    k = index(v) if v is not None else -1
                    if 16 <= k <= 20:
                        dots.setdefault(k, []).append((x, y))
        return dots

    tags = {}
    for name, first, last in s.tags:
        key = name.strip().lower()
        if key not in acts:
            notes.append(f"tag {name!r} isn't an animation the board has; skipped")
        elif key in tags:
            notes.append(f"tag {name!r} is there twice; the first one counts")
        elif not 1 <= last - first + 1 <= 9:
            problems.append(f"{key} has {last - first + 1} frames; the board plays 1 to 9")
        else:
            tags[key] = (first, last)
    if "idle" not in tags:
        problems.append("there's no idle tag: every other animation falls back to it")
        return None, None, None, pal, problems, notes

    def source(act):
        seen = act
        while act not in tags:
            act = STAND_IN[act]
        if act != seen:
            notes.append(f"no {seen} tag: it plays {act}")
        return act

    frames, anch, entries, cache, default = [], [], [], {}, None
    first_idle = tags["idle"][0]
    for act in acts:
        src = source(act)
        a, b = tags[src]
        ms_list, prev = [], None
        for f in range(a, b + 1):
            if f not in cache:
                px, bad = frame_px(f)
                if bad:
                    x, y, k = bad
                    what = f"color {k}" if k >= 0 else "a color that isn't in the palette"
                    problems.append(f"frame {f + 1} ({src}) uses {what} at x {x}, y {y}: the pal can use colors 0-15 only")
                cache[f] = (px, frame_dots(f))
            px, dots = cache[f]
            frames.append(bytes((px[y * w + x] << 4) | px[y * w + x + 1] for y in range(h) for x in range(0, w, 2)))
            points = {}
            for k in (16, 18, 19, 20):
                if dots.get(k):
                    points[k] = dots[k][0]
            if len(dots.get(17, [])) >= 2:
                xs = sorted(dots[17])
                points[17] = (xs[0][0], xs[-1][0], min(p[1] for p in xs))
            elif dots.get(17):
                problems.append(f"frame {f + 1} ({src}) has one eye dot: put one on the top-left pixel of each eye")
            if f == first_idle:
                default = dict(points)
            for k in (16, 17, 18, 19, 20):  # a missing dot: the last frame's, or idle's
                if k not in points:
                    points[k] = (prev or {}).get(k) or (default or {}).get(k)
            prev = points
            if any(v is None for v in points.values()):
                missing = [name for k, _, name in MARKERS if points[k] is None]
                problems.append(f"frame {f + 1} ({src}): no {', '.join(m.split(': ')[1] for m in missing)} dot here or in the first idle frame")
                points = {k: v or ((0, 0, 0) if k == 17 else (0, 0)) for k, v in points.items()}
            (hx, top), (el, er, ey), (nx, ny), (rx, ry), (mx, my) = (points[k] for k in (16, 17, 18, 19, 20))
            anch += [hx, top, el, er, ey, nx, ny, rx, ry, mx, my]
            ms_list.append(0 if act == "look" else max(20, min(5000, s.durations[f] or 100)))
        if act == "look" and len(ms_list) < 9:  # the directions she didn't draw look straight ahead
            notes.append(f"look has {len(ms_list)} of 9 directions; the rest look straight ahead")
            first = len(frames) - len(ms_list)
            for _ in range(9 - len(ms_list)):
                frames.append(frames[first])
                anch += anch[first * 11:first * 11 + 11]
                ms_list.append(0)
        entries.append((len(frames) - len(ms_list), len(ms_list), ms_list))
    if default is None or len(default) < 5:
        problems.append("the first idle frame needs all five kinds of anchor dot (see the template)")
    return frames, anch, entries, pal, problems, notes


def species(path: Path, acts, w, h):
    """A SPECIES entry for make_pixel_pets.py, or exits with what's wrong."""
    frames, anch, entries, pal, problems, notes = load(path, acts, w, h)
    meta_path = path.with_suffix(".json")
    meta = json.loads(meta_path.read_text()) if meta_path.exists() else {}
    for n in notes:
        print(f"  {path.name}: {n}")
    if problems:
        sys.exit(f"{path} can't go in the pack:\n  " + "\n  ".join(dict.fromkeys(problems)))
    nick = meta.get("nick") or path.stem.replace("_", " ").title()
    sp = {"name": meta.get("name", nick), "nick": nick, "group": meta.get("group", "Originals"),
          "lines": meta.get("lines", []), "kid": bool(meta.get("person")), "no_scarf": not meta.get("scarf", False),
          "drawn": (frames, anch, entries)}
    sp.update({i: pal[i] for i in range(1, 16)})
    return sp


def preview(path: Path, out: Path, scale=4):
    import make_pixel_pets as M
    import struct
    import zlib
    frames, anch, entries, pal, problems, notes = load(path, M.ACTS, M.W, M.H)
    for line in notes + problems:
        print(" ", line)
    if not frames:
        return
    cols = max(c for _, c, _ in entries)
    cw, ch = M.W * scale + 4, M.H * scale + 4
    W, H = cols * cw, len(entries) * ch
    img = bytearray(bytes((43, 29, 58)) * (W * H))
    for row, (first, count, _) in enumerate(entries):
        for c in range(count):
            fr = frames[first + c]
            for y in range(M.H):
                for x in range(M.W):
                    v = fr[(y * M.W + x) >> 1]
                    k = v & 15 if x & 1 else v >> 4
                    if not k:
                        continue
                    for dy in range(scale):
                        o = ((row * ch + 2 + y * scale + dy) * W + c * cw + 2 + x * scale) * 3
                        img[o:o + 3 * scale] = bytes(pal[k]) * scale
    raw = b"".join(b"\x00" + bytes(img[y * W * 3:(y + 1) * W * 3]) for y in range(H))
    chunk = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    out.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 2, 0, 0, 0))
                    + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))
    print(f"{out}: one row per animation, in the board's order")


if __name__ == "__main__":
    a = sys.argv[1:]
    if len(a) >= 2 and a[0] == "template":
        template(Path(a[1]), from_key=a[a.index("--from") + 1] if "--from" in a else None)
    elif len(a) >= 2 and a[0] == "check":
        import make_pixel_pets as M
        p = Path(a[1])
        if "--preview" in a:
            preview(p, Path(a[a.index("--preview") + 1]))
        else:
            sp = species(p, M.ACTS, M.W, M.H)
            print(f"{p}: fine, {sp['nick']} with {len(sp['drawn'][0])} frames")
    else:
        sys.exit(__doc__)
