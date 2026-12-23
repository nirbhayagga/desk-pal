"""Hats, food, drinks and decorations drawn by hand, in Aseprite.

    python3 -I -B tools/prop_art.py export DIR            every prop as DIR/<name>.aseprite, and DIR/props.txt
    python3 -I -B tools/prop_art.py export DIR --mine     the same, with your own pack's versions
    python3 -I -B tools/prop_art.py check FILE            is it ready for the build?
    python3 -I -B tools/prop_art.py check FILE --preview OUT.png

A file has three layers: "reference" (the original, hidden), "prop" (draw here) and "anchor" (one
dot: the pixel the board puts at the spot it places the thing, such as the top of a pal's head for
a hat). It uses the props' own 38 colors; color 0 is see-through. The canvas can be any size up to
255 x 255, and only the drawn part counts.

Something new, that the app doesn't have yet:

    python3 -I -B tools/prop_art.py new dish pho DIR      DIR/pho.aseprite and pho.json, to start from
    python3 -I -B tools/prop_art.py new drink matcha DIR
    python3 -I -B tools/prop_art.py new hat beret DIR

It starts as a copy of one of the app's, with the anchor where it belongs. The .json has its name
on the menu ("label"), in a sentence ("name": "Mmm, pho!"), and for food what it goes with
("tags": any of mexican, indian, cold, hot, fizzy; a pal craves hot things on cold days). Put both
files in extras/ (the public build) or tools/mine/extras/ (only yours): a dish and a drink show up
on the menu, a hat in Dress up. A pack takes 24 extras, and a menu page 24 dishes or drinks.

A drawn prop takes the place of the app's one of the same name: props/<name>.aseprite (in the
public build) or tools/mine/props/<name>.aseprite (only in yours). The next build puts it in the
pack (make_pixel_pets.py pack).
"""
import struct
import sys
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import aseprite  # noqa: E402

PAD = 8          # empty pixels around an exported prop, to draw a bigger one
ANCHOR = 39      # the palette entry of the anchor dot (the props use 0 to 38)
ANCHOR_RGB = (0, 255, 255)
ABOUT = {  # what the names mean, for props.txt
    "santa": "hat: December", "witch": "hat: Halloween", "nightcap": "hat: asleep", "party": "hat: birthdays and parties",
    "leprechaun": "hat: St. Patrick's Day", "bunny": "ears: Easter", "showgirl": "headdress: Las Vegas",
    "scarf": "worn when it's cold", "umbrella": "held when it rains", "hearts": "float up when a pal is petted",
    "can": "the soda two pals share", "bowl": "a pet's food bowl", "bento": "a person's lunch box", "table": "the table meals are on",
    "envelope": "a letter that has come", "petbed_back": "the pet bed, behind the pal", "petbed_front": "the pet bed, in front of the pal",
    "tree": "decoration: December", "gifts": "decoration: December", "pumpkin": "decoration: Halloween",
    "bat1": "decoration: Halloween (wings up)", "bat2": "decoration: Halloween (wings down)", "cake": "decoration: birthdays",
    "eggs": "decoration: Easter", "clover": "decoration: St. Patrick's Day", "potgold": "decoration: St. Patrick's Day",
    "lantern": "decoration: Lunar New Year", "flowers": "decoration: Valentine's Day and anniversaries",
    "diyas": "decoration: Diwali", "marigolds": "decoration: Dia de los Muertos", "papel": "decoration: Dia de los Muertos",
    "pinata": "decoration: Cinco de Mayo",
}


def about(name):
    if name in ABOUT:
        return ABOUT[name]
    if name.startswith("d_"):
        return "food: " + name[2:].replace("_", " ")
    if name.startswith("k_"):
        return "drink: " + name[2:].replace("_", " ")
    if name.startswith("sl_"):
        return "slot machine symbol: " + name[3:]
    if name.startswith("icon_"):
        return "weather icon: " + name[5:] + " (keep it within 12 x 12)"
    return ""


def color_names(M):
    names = [""] * len(M.PROP_PAL)
    for k, v in vars(M).items():
        if k.startswith("P_") and isinstance(v, int) and 0 <= v < len(names) and not names[v]:
            names[v] = k[2:].lower()
    words = {"t": "see-through", "out": "outline"}
    full = lambda n: words.get(n, ("dark " + n[1:]) if n[0] == "d" and n[1:] in names else ("light " + n[1:]) if n[0] == "l" and n[1:] in names else n)
    return [full(n) if n else "" for n in names]


def current(M):
    """name -> (w, h, ax, ay, rows), with the pack's own versions in place of the app's."""
    props = dict(M.all_props())
    for name, fn in M.PROP_OVERRIDES.items():
        f, (ax, ay) = fn()[:2]
        pts = [(x, y) for y in range(f.h) for x in range(f.w) if f.px[y][x]]
        x0, x1 = min(x for x, _ in pts), max(x for x, _ in pts)
        y0, y1 = min(y for _, y in pts), max(y for _, y in pts)
        props[name] = (x1 - x0 + 1, y1 - y0 + 1, ax - x0, ay - y0, [[f.px[y][x] for x in range(x0, x1 + 1)] for y in range(y0, y1 + 1)])
    return props


def export(out: Path, M, only=()):
    out.mkdir(parents=True, exist_ok=True)
    props, names = current(M), color_names(M)
    unknown = [n for n in only if n not in props]
    if unknown:
        sys.exit(f"no prop called {', '.join(unknown)}. The names: {' '.join(props)}")
    listing = ["What each file is. Keep the file names: the name says which thing it replaces.", ""]
    for name, (w, h, ax, ay, rows) in props.items():
        listing.append(f"{name + '.aseprite':28}{about(name)}")
        if only and name not in only:
            continue
        # room around it; the anchor can sit outside the drawing (a hat's is under it), so it gets room too
        left, top = PAD + max(0, -ax), PAD + max(0, -ay)
        W = max(left + max(w, ax + 1) + PAD, 16)
        H = max(top + max(h, ay + 1) + PAD, 16)
        s = aseprite.Sprite(W, H)
        s.palette = [(0, 0, 0, 0, "see-through")] + [(*M.PROP_PAL[i], 255, names[i]) for i in range(1, len(M.PROP_PAL))]
        s.palette.append((*ANCHOR_RGB, 255, "anchor: where the board places it"))
        px = [0] * (W * H)
        for y, row in enumerate(rows):
            for x, v in enumerate(row):
                px[(top + y) * W + left + x] = v
        dot = [0] * (W * H)
        dot[(top + ay) * W + left + ax] = ANCHOR
        s.layers = [aseprite.Layer("reference: the original", aseprite.EDITABLE | aseprite.REFERENCE, opacity=120),
                    aseprite.Layer("prop"), aseprite.Layer("anchor")]
        s.cels = {(0, 0): (0, 0, W, H, list(px)), (1, 0): (0, 0, W, H, px), (2, 0): (0, 0, W, H, dot)}
        s.durations = [100]
        aseprite.write(out / f"{name}.aseprite", s)
    (out / "props.txt").write_text("\n".join(listing) + "\n")
    print(f"{out}: {len(only) or len(props)} props, and props.txt")


def load(path: Path, M):
    """((w, h, ax, ay, rows), problems)"""
    try:
        s = aseprite.read(path)
    except (OSError, ValueError, IndexError, struct.error) as e:
        return None, [str(e)]
    n = len(M.PROP_PAL)
    by_rgb = {}
    for i, c in enumerate(M.PROP_PAL):
        if i:
            by_rgb.setdefault(tuple(c), i)
    by_rgb[ANCHOR_RGB] = ANCHOR
    if s.depth == 8:  # her palette, in case she changed or reordered it: go by the color, then by the slot
        slot = {}
        for i, e in enumerate(s.palette):
            same = 0 < i < n and tuple(e[:3]) == tuple(M.PROP_PAL[i])  # two slots share a yellow: one of them blinks
            slot[i] = 0 if i == s.transparent else i if same else by_rgb.get(tuple(e[:3]), -1)
        index = lambda v: slot.get(v, -1)
    else:
        index = lambda v: by_rgb.get(tuple(v[:3]), -1)
    px, dots, bad = {}, [], None
    for li, L in enumerate(s.layers):
        name = L.name.lower()
        if L.kind != 0 or L.reference or not s.shown(li) or name.startswith(("reference", "guide")):
            continue
        for y in range(s.h):
            for x in range(s.w):
                v = s.cel_pixel(li, 0, x, y)
                if v is None:
                    continue
                k = index(v)
                if k == ANCHOR:
                    dots.append((x, y))
                elif name.startswith("anchor"):
                    continue
                elif not 0 <= k < n:
                    bad = bad or (x, y)
                elif k:
                    px[(x, y)] = k
    problems = []
    if bad:
        problems.append(f"the pixel at x {bad[0]}, y {bad[1]} has a color that isn't one of the props' {n - 1}: pick it from the palette")
    if not px:
        problems.append("nothing is drawn on it")
    if len(dots) != 1:
        problems.append("the anchor layer needs one dot in the anchor color (the last one in the palette)" if not dots
                        else f"there are {len(dots)} anchor dots; it takes one")
    if problems:
        return None, problems
    x0, x1 = min(x for x, _ in px), max(x for x, _ in px)
    y0, y1 = min(y for _, y in px), max(y for _, y in px)
    w, h, ax, ay = x1 - x0 + 1, y1 - y0 + 1, dots[0][0] - x0, dots[0][1] - y0
    if w > 255 or h > 255:
        problems.append(f"the drawing is {w} x {h}; 255 x 255 is the most")
    if not (-128 <= ax <= 127 and -128 <= ay <= 127):
        problems.append("the anchor dot is too far from the drawing")
    if problems:
        return None, problems
    return (w, h, ax, ay, [[px.get((x, y), 0) for x in range(x0, x1 + 1)] for y in range(y0, y1 + 1)]), []


def overrides(folder: Path, M):
    """name -> function for PROP_OVERRIDES, for every drawn prop in the folder; exits with what's wrong."""
    out, known = {}, M.all_props()
    for path in sorted(folder.glob("*.ase*")) if folder.is_dir() else []:
        name = path.stem
        if name not in known:
            sys.exit(f"{path}: there's no prop called {name!r} to replace. The names: {' '.join(known)}")
        prop, problems = load(path, M)
        if problems:
            sys.exit(f"{path} can't go in the pack:\n  " + "\n  ".join(problems))
        w, h, ax, ay, rows = prop
        ow, oh = known[name][:2]
        if name.startswith("icon_") and (w > 12 or h > 12):
            sys.exit(f"{path}: a weather icon is 12 x 12 at most; this one is {w} x {h}")

        def fn(w=w, h=h, ax=ax, ay=ay, rows=rows):
            f = M.Frame(w, h)
            f.px = [list(r) for r in rows]
            return f, (ax, ay)
        out[name] = fn
        print(f"drawn prop {name}: {w} x {h}" + (f" (the app's is {ow} x {oh})" if (w, h) != (ow, oh) else ""))
    return out


KINDS = {"dish": (0, "d_ramen"), "drink": (1, "k_boba"), "hat": (2, "party")}  # kind: its number, and what a new one starts from
TAGS = {"mexican": 1, "indian": 2, "cold": 4, "hot": 8, "fizzy": 16}


def new(kind, name, out: Path, M):
    import json
    if kind not in KINDS:
        sys.exit(f"a new one is a {', a '.join(KINDS)}")
    if name in M.all_props():
        sys.exit(f"the app has a prop called {name!r} already: redraw that one (export), or pick another name")
    tmp = out / ".start"
    export(tmp, M, [KINDS[kind][1]])
    out.mkdir(parents=True, exist_ok=True)
    (tmp / f"{KINDS[kind][1]}.aseprite").replace(out / f"{name}.aseprite")
    (tmp / "props.txt").unlink()
    tmp.rmdir()
    label = name.replace("_", " ").capitalize()
    meta = {"kind": kind, "label": label}
    if kind != "hat":
        meta.update(name=label.lower(), tags=[])
    (out / f"{name}.json").write_text(json.dumps(meta, indent=1) + "\n")
    print(f"{out}/{name}.aseprite and {name}.json: a copy of {KINDS[kind][1]} to draw over")


def extras(folder: Path, M):
    """[(kind, tags, label, name, prop)] for make_pixel_pets.EXTRAS; exits with what's wrong."""
    import json
    out = []
    for path in sorted(folder.glob("*.ase*")) if folder.is_dir() else []:
        meta_path = path.with_suffix(".json")
        if not meta_path.exists():
            sys.exit(f"{path}: it needs {meta_path.name} next to it (prop_art.py new makes both)")
        try:
            meta = json.loads(meta_path.read_text())
        except ValueError as e:
            sys.exit(f"{meta_path}: {e}")
        kind = meta.get("kind")
        label, name = str(meta.get("label") or path.stem.replace("_", " ").capitalize()), str(meta.get("name") or "")
        wrong = [t for t in meta.get("tags", []) if t not in TAGS]
        problems = []
        if kind not in KINDS:
            problems.append(f'"kind" is one of {", ".join(KINDS)}')
        if wrong:
            problems.append(f'"tags" can be {", ".join(TAGS)}; not {", ".join(map(str, wrong))}')
        if len(label) > 19 or len(name) > 31:
            problems.append('"label" is 19 letters at most, "name" 31')
        try:
            (label + name).encode("cp437")
        except UnicodeEncodeError:
            problems.append("the board doesn't have one of the letters in its label or name")
        prop, more = load(path, M)
        problems += more
        if problems:
            sys.exit(f"{path} can't go in the pack:\n  " + "\n  ".join(problems))
        out.append((KINDS[kind][0], sum(TAGS[t] for t in meta.get("tags", [])), label, name, prop))
        print(f"new {kind} {label}: {prop[0]} x {prop[1]}")
    return out


def png(path: Path, w, h, rgb):
    raw = b"".join(b"\x00" + bytes(rgb[y * w * 3:(y + 1) * w * 3]) for y in range(h))
    chunk = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                     + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def preview(prop, out: Path, M, scale=6):
    w, h, ax, ay, rows = prop
    W, H = (w + 4) * scale, (h + 4) * scale
    img = bytearray(bytes((43, 29, 58)) * (W * H))
    for y, row in enumerate(rows):
        for x, v in enumerate(row):
            if v:
                for dy in range(scale):
                    o = (((y + 2) * scale + dy) * W + (x + 2) * scale) * 3
                    img[o:o + 3 * scale] = bytes(M.PROP_PAL[v]) * scale
    png(out, W, H, img)
    print(f"{out}: {w} x {h}, the anchor at x {ax}, y {ay} from its top-left corner")


if __name__ == "__main__":
    a = [x for x in sys.argv[1:] if x != "--mine"]
    import make_pixel_pets as M
    if "--mine" in sys.argv and not M.use_mine():
        sys.exit("no tools/mine/pets_mine.py")
    if len(a) >= 2 and a[0] == "export":
        export(Path(a[1]), M, a[2:])
    elif len(a) >= 4 and a[0] == "new":
        new(a[1], a[2], Path(a[3]), M)
    elif len(a) >= 2 and a[0] == "check":
        p = Path(a[1])
        if p.stem not in M.all_props() and not p.with_suffix(".json").exists():
            sys.exit(f"{p}: there's no prop called {p.stem!r}, and no {p.stem}.json for something new. The names: {' '.join(M.all_props())}")
        prop, problems = load(p, M)
        if problems:
            sys.exit(f"{p} can't go in the pack:\n  " + "\n  ".join(problems))
        if "--preview" in a:
            preview(prop, Path(a[a.index("--preview") + 1]), M)
        else:
            print(f"{p}: fine, {prop[0]} x {prop[1]}")
    else:
        sys.exit(__doc__)
