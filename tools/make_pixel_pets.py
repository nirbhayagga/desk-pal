#!/usr/bin/env python3
"""Generate the pixel-art pets: every animal is built from parts and posed per frame.

    python3 -I -B tools/make_pixel_pets.py preview DIR       # contact sheets as PNGs, for checking
    python3 -I -B tools/make_pixel_pets.py build             # props, skyline, rooms, fallback pet (src/)
    python3 -I -B tools/make_pixel_pets.py pack OUT.bin      # the asset pack: every pet, compressed

The pets live in an asset pack in their own flash partition (src/pack.h has the format), so the
app stays small and the art can be updated on its own. The app keeps one pet built in, for a
board whose pack is missing. Your own pets: tools/mine/pets_mine.py (never committed) defines
customize(module), which can add species and set PROP_OVERRIDES; "pack OUT --mine" uses it.
The PlatformIO build makes the right pack and flashes it with the app (tools/pio_prebuild.py).

Frames are 32x38 with a 16-color palette (index 0 is transparent). The screen draws
them at 2x, so a pet is 64x76 pixels.
"""
import math
import sys
from pathlib import Path

W, H = 32, 38
Y0 = 6  # headroom above the head for jumps and hats

# Palette slots shared by every pet; each species fills in its own colors.
T, OUT, BASE, SHADE, LIGHT, INNER, DARK, EYE, WHITE, BLUSH, PAPER2, RED, ACC, ACC2, BOWL, FOOD = range(16)

COMMON = {
    EYE: (30, 22, 36), WHITE: (255, 255, 255), BLUSH: (255, 140, 170), PAPER2: (196, 186, 214),
    RED: (226, 60, 90), BOWL: (90, 150, 230), FOOD: (196, 130, 70),
}

SPECIES = {
    "polar_bear": {
        "name": "Polar bear", "nick": "Snowball",
        OUT: (58, 66, 96), BASE: (242, 246, 252), SHADE: (196, 206, 228), LIGHT: (255, 255, 255),
        INNER: (232, 190, 204), DARK: (40, 40, 52), ACC: (226, 72, 96), ACC2: (176, 40, 70),
        "ears": "round", "muzzle": True, "scarf": True, "tail": "stub", "no_scarf": True,
    },
    "capybara": {
        "name": "Capybara", "nick": "Pepper",
        OUT: (78, 50, 32), BASE: (184, 128, 78), SHADE: (146, 96, 56), LIGHT: (210, 164, 112),
        INNER: (150, 100, 64), DARK: (62, 40, 28), ACC: (255, 158, 40), ACC2: (80, 170, 80),
        "ears": "tiny", "head": "wide", "snout": True, "orange": True, "sleepy_eyes": True,
    },
    "raccoon": {
        "name": "Raccoon", "nick": "Bandit",
        OUT: (44, 44, 56), BASE: (146, 146, 160), SHADE: (110, 110, 126), LIGHT: (226, 226, 232),
        INNER: (226, 226, 232), DARK: (58, 58, 72), ACC: (90, 90, 106), ACC2: (58, 58, 72),
        "ears": "pointy", "mask": True, "tail": "striped", "muzzle": True,
    },
    "monkey": {
        "name": "Monkey", "nick": "Mango",
        OUT: (64, 40, 26), BASE: (156, 100, 62), SHADE: (120, 74, 46), LIGHT: (244, 206, 166),
        INNER: (244, 206, 166), DARK: (70, 44, 30), ACC: (250, 220, 70), ACC2: (190, 160, 40),
        "ears": "side", "faceplate": True, "tail": "curly",
    },
    "kitten": {
        "name": "Kitten", "nick": "Mochi",
        OUT: (98, 86, 124), BASE: (250, 250, 253), SHADE: (214, 214, 232), LIGHT: (255, 255, 255),
        INNER: (255, 172, 196), DARK: (160, 150, 180), ACC: (255, 104, 160), ACC2: (206, 56, 118),
        EYE: (40, 58, 116),
        "ears": "cat", "tail": "cat", "whiskers": True, "bow": True, "pink_nose": True,
    },
    "bean": {
        "name": "Party bean", "nick": "Jackpot",
        OUT: (120, 40, 90), BASE: (255, 132, 186), SHADE: (222, 92, 154), LIGHT: (255, 206, 228),
        INNER: (255, 228, 206), DARK: (60, 30, 50), ACC: (255, 206, 60), ACC2: (220, 160, 30),
        "bean": True, "no_scarf": True, "speckles": True,
    },
    "dino_cat": {
        "name": "Dino cat", "nick": "Biscuit",
        OUT: (34, 74, 44), BASE: (118, 196, 96), SHADE: (78, 154, 74), LIGHT: (255, 242, 222),
        INNER: (255, 158, 172), DARK: (70, 52, 44), ACC: (255, 196, 64), ACC2: (222, 144, 40),
        "hood": "dino", "tail": "dino", "pink_nose": True, "belly": True, "no_scarf": True,
    },
    "monster": {
        "name": "Fuzzy monster", "nick": "Fuzz",
        OUT: (74, 48, 112), BASE: (184, 146, 232), SHADE: (146, 108, 200), LIGHT: (226, 208, 250),
        INNER: (255, 170, 196), DARK: (60, 40, 80), ACC: (255, 216, 120), ACC2: (212, 164, 70),
        "bean": True, "blob": "fuzzy", "horns": True, "fang": True, "eye_gap": 3.5, "no_scarf": True,
    },
}


# ---------- shapes (sets of pixel coordinates) ----------

def ellipse(cx, cy, rx, ry):
    return {(x, y) for x in range(math.floor(cx - rx) - 1, math.ceil(cx + rx) + 1)
            for y in range(math.floor(cy - ry) - 1, math.ceil(cy + ry) + 1)
            if ((x + 0.5 - cx) / rx) ** 2 + ((y + 0.5 - cy) / ry) ** 2 <= 1}


def circle(cx, cy, r):
    return ellipse(cx, cy, r, r)


def rect(x0, y0, x1, y1):  # inclusive
    return {(x, y) for x in range(x0, x1 + 1) for y in range(y0, y1 + 1)}


def triangle(a, b, c):
    def side(p, q, r):
        return (p[0] - r[0]) * (q[1] - r[1]) - (q[0] - r[0]) * (p[1] - r[1])
    out = set()
    xs, ys = [p[0] for p in (a, b, c)], [p[1] for p in (a, b, c)]
    for x in range(math.floor(min(xs)) - 1, math.ceil(max(xs)) + 1):
        for y in range(math.floor(min(ys)) - 1, math.ceil(max(ys)) + 1):
            p = (x + 0.5, y + 0.5)
            d1, d2, d3 = side(p, a, b), side(p, b, c), side(p, c, a)
            if not ((d1 < 0 or d2 < 0 or d3 < 0) and (d1 > 0 or d2 > 0 or d3 > 0)):
                out.add((x, y))
    return out


def shift(s, dx, dy):
    return {(x + dx, y + dy) for x, y in s}


def line(x0, y0, x1, y1):
    n = max(1, round(max(abs(x1 - x0), abs(y1 - y0))))
    return {(round(x0 + (x1 - x0) * k / n), round(y0 + (y1 - y0) * k / n)) for k in range(n + 1)}


# ---------- drawing ----------

class Frame:
    def __init__(self, w=W, h=H):
        self.w, self.h = w, h
        self.px = [[T] * w for _ in range(h)]
        self.anch = None

    def set(self, x, y, c):
        if 0 <= x < self.w and 0 <= y < self.h:
            self.px[y][x] = c

    def fill(self, pts, c):
        for x, y in pts:
            self.set(x, y, c)

    def part(self, mask, fill, shade=None, light=None, light_color=LIGHT, outline=OUT):
        """Fill a shape with a 1-pixel outline, a shaded bottom-right band, and an optional lighter patch."""
        for x, y in mask:
            edge = any((x + dx, y + dy) not in mask for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)))
            if edge:
                c = outline
            elif light and (x, y) in light:
                c = light_color
            elif shade is not None and ((x, y + 2) not in mask or (x + 2, y) not in mask):
                c = shade
            else:
                c = fill
            self.set(x, y, c)

    def dots(self, pts, c):
        for x, y in pts:
            self.set(x, y, c)


def fuzz(f, mask, every=3):
    """Ragged fur: some edge pixels get a tuft one pixel out (the same tufts every frame, relative to the shape)."""
    x0 = min(x for x, _ in mask)
    y0 = min(y for _, y in mask)
    for x, y in sorted(mask):
        for ddx, ddy in ((0, -1), (-1, 0), (1, 0)):
            q = (x + ddx, y + ddy)
            if q not in mask and ((x - x0) * 7 + (y - y0) * 13) % every == 0:
                f.set(*q, OUT)


def blob_body(f, sp, pose, g):
    """A pet that is all head: a round lumpy body with the face on it. Returns the face center."""
    dx, dy, sq, bx, lift = g["dx"], g["dy"], g["sq"], g["bx"], g["lift"]
    for i, side in enumerate((-1, 1)):
        f.part(ellipse(bx + side * 4.5, Y0 + 30.5 + dy + lift[i], 2.8, 2.1), BASE, SHADE)
    top = Y0 + 6 + dy + sq
    body = (ellipse(bx, Y0 + 19 + dy + sq * 0.5, 10 + max(0, sq) * 0.4, 12.5 - sq * 0.5)
            | ellipse(bx - 0.5, Y0 + 12 + dy + sq, 9, 6.5))
    if sp.get("horns"):
        for s in (-1, 1):
            f.part(triangle((bx + s * 3.5, top + 3), (bx + s * 8, top + 4), (bx + s * 7.5, top - 3)), ACC, ACC2)
    belly = ellipse(bx, Y0 + 24 + dy, 6, 4.5) if sp.get("belly", True) else None
    f.part(body, BASE, SHADE, light=belly, light_color=LIGHT)
    if sp.get("blob") == "fuzzy":
        fuzz(f, body)
    g["top"] = top
    return bx, Y0 + 13 + dy + sq


def hood_head(f, sp, pose, g, hx, hy):
    """A costume hood over the whole head, with the face peeking out of an opening. Returns the opening."""
    head = circle(hx, hy, 9.3)
    f.part(head, BASE, SHADE)
    face = ellipse(hx, hy + 1.5, 6.6, 5.6)
    f.part(face, LIGHT, outline=SHADE)
    if sp.get("hood") == "dino":  # spikes along the top of the hood
        for sx, sy, tip in ((-5, -7.5, -1), (0, -9.2, 0), (5, -7.5, 1)):
            f.part(triangle((hx + sx - 2.6, hy + sy + 1), (hx + sx + 2.6, hy + sy + 1), (hx + sx + tip, hy + sy - 3.6)), ACC, ACC2)
    return face


# A chibi kid (for people and characters): a big head, a short torso in clothes, pants and shoes.
# "kid" can name the palette slots its clothes use; hooks draw the rest: "hair_back" (behind the
# head), "hair" (over it), "outfit" (over the torso), and the usual eyes/mouth/after.
KID = {"top": ACC, "top_shade": ACC2, "pants": LIGHT, "shoes": EYE, "sleeves": True}


def kid_parts(sp):
    k = sp.get("kid")
    return {**KID, **k} if isinstance(k, dict) else KID


def kid_body(f, sp, pose, g):
    k = kid_parts(sp)
    dx, dy, sq, bx, lift = g["dx"], g["dy"], g["sq"], g["bx"], g["lift"]
    for i, side in enumerate((-1, 1)):
        x0 = bx - 5 if side < 0 else bx + 1
        f.part(rect(x0, Y0 + 26 + dy, x0 + 4, Y0 + 29 + dy + lift[i]), k["pants"], outline=OUT)
        f.part(ellipse(bx + side * 3.2, Y0 + 30.6 + dy + lift[i], 2.8, 1.6), k["shoes"], outline=OUT)
    torso = ellipse(bx, Y0 + 21.5 + dy + sq * 0.5, 6.6 + max(0, sq) * 0.3, 3.6) | rect(bx - 6, Y0 + 21 + dy + sq // 2, bx + 5, Y0 + 27 + dy)
    f.part(torso, k["top"], k["top_shade"])
    g["torso"] = torso
    if "outfit" in sp.get("hooks", {}):
        sp["hooks"]["outfit"](f, sp, pose, g)


def kid_head(f, sp, pose, g, hx, hy):
    hooks = sp.get("hooks", {})
    if "hair_back" in hooks:
        hooks["hair_back"](f, sp, pose, g, hx, hy)
    for s in (-1, 1):
        f.part(circle(hx + s * 8.2, hy + 1.5, 1.9), BASE, SHADE)  # ears
    f.part(ellipse(hx, hy + 0.5, 8.6, 8.2), BASE, SHADE)
    if "hair" in hooks:
        hooks["hair"](f, sp, pose, g, hx, hy)


def eye_cols(sp, hxe, lx):
    """Left pixel of each 2-wide eye."""
    gap = sp.get("eye_gap", 2.5 if sp.get("bean") else 4.5)
    return round(hxe - gap - 1) + lx, round(hxe + gap - 1) + lx


def draw_eyes(f, sp, hx, hy, state, look=(0, 0)):
    dx, dy = look
    ey = hy - (2 if sp.get("head") == "wide" else 0) + (1 if sp.get("bean") or sp.get("hood") else 0) + sp.get("eye_dy", 0)
    for side, x0 in zip((-1, 1), eye_cols(sp, hx, dx)):
        y0 = ey - 1 + dy
        if state == "open":
            tall = 2 if sp.get("sleepy_eyes") else 3
            f.dots([(x0, y0 + i) for i in range(tall)] + [(x0 + 1, y0 + i) for i in range(tall)], EYE)
            f.set(x0, y0, WHITE)
        elif state == "happy":  # ^ ^
            f.dots([(x0 - 1, y0 + 2), (x0, y0 + 1), (x0 + 1, y0 + 1), (x0 + 2, y0 + 2)], EYE)
        elif state == "closed":  # sleeping
            f.dots([(x0 - 1, y0 + 2), (x0, y0 + 2), (x0 + 1, y0 + 2), (x0 + 2, y0 + 2)], EYE)
        elif state == "heart":
            f.dots([(x0 - 1, y0), (x0, y0 + 1), (x0 + 1, y0), (x0 + 2, y0), (x0 + 3, y0 + 1) if False else (x0 + 2, y0),
                    (x0 - 1, y0 + 1), (x0, y0 + 1), (x0 + 1, y0 + 1), (x0 + 2, y0 + 1),
                    (x0, y0 + 2), (x0 + 1, y0 + 2)], RED)
            f.set(x0 + 1, y0, T if False else RED)
            f.set(x0, y0, RED)
            f.set(x0 + 1, y0, BLUSH)
        elif state == "squeeze":  # > <
            inner = x0 + (1 if side < 0 else 0)
            f.dots([(x0 + (0 if side < 0 else 1), y0), (inner + (1 if side < 0 else -1) * 0, y0 + 1),
                    (x0 + (0 if side < 0 else 1), y0 + 2)], EYE)
            f.set(x0 + (1 if side < 0 else 0), y0 + 1, EYE)
        elif state == "sad":
            f.dots([(x0, y0 + 1), (x0 + 1, y0 + 1), (x0, y0 + 2), (x0 + 1, y0 + 2)], EYE)
            f.set(x0, y0 + 1, WHITE)
            # brows slope down toward the outside
            f.dots([(x0 + (0 if side < 0 else 1), y0 - 1), (x0 + (-1 if side < 0 else 2), y0)], DARK)


def draw_mouth(f, sp, hx, hy, state):
    my = hy + (5 if sp.get("snout") else 4) - (1 if sp.get("bean") else 0) + (1 if sp.get("hood") else 0) + sp.get("mouth_dy", 0)
    cx = round(hx)  # mouth spans cx-1 .. cx
    if sp.get("no_nose"):
        pass
    elif sp.get("snout"):
        f.dots([(cx - 2, my - 2), (cx + 1, my - 2)], DARK)  # nostrils
    elif sp.get("pink_nose"):
        f.dots([(cx - 1, my - 2), (cx, my - 2)], INNER)
        f.set(cx - 1, my - 1, OUT)  # the little line down to the mouth
    elif not sp.get("bean"):
        f.dots([(cx - 1, my - 2), (cx, my - 2)], DARK)  # nose
        if sp.get("muzzle") or sp.get("faceplate"):
            f.set(cx - 1, my - 2, DARK)
    if state == "smile":
        f.dots([(cx - 2, my), (cx - 1, my + 1), (cx, my + 1), (cx + 1, my)], EYE)
    elif state == "w":
        f.dots([(cx - 2, my), (cx - 1, my + 1), (cx, my), (cx + 1, my + 1), (cx + 2, my)], EYE)
    elif state == "open":
        f.dots([(cx - 1, my), (cx, my), (cx - 2, my + 1), (cx + 1, my + 1), (cx - 1, my + 2), (cx, my + 2)], EYE)
        f.dots([(cx - 1, my + 1), (cx, my + 1)], RED)
    elif state == "frown":
        f.dots([(cx - 2, my + 1), (cx - 1, my), (cx, my), (cx + 1, my + 1)], EYE)
    elif state == "flat":
        f.dots([(cx - 1, my), (cx, my)], EYE)
    if sp.get("fang") and state in ("smile", "w", "open"):
        f.dots([(cx + 1, my + 1), (cx + 1, my + 2)] if state != "open" else [(cx + 1, my + 1)], WHITE)


def draw_pet(sp, pose):
    """pose keys: dy, dx, squash, head_dy, look, eyes, mouth, arms, feet, blush, prop, hat, tail"""
    f = Frame()
    dx, dy = pose.get("dx", 0), pose.get("dy", 0)
    sq = pose.get("squash", 0)  # >0 squashes down, <0 stretches up
    hx, hy = 16 + dx + pose.get("head_dx", 0), Y0 + 12 + dy + pose.get("head_dy", 0) + max(0, sq)
    bx, by = 16 + dx, Y0 + 24 + dy
    arms, feet = pose.get("arms", "down"), pose.get("feet", "stand")
    rice = sp.get("kid") and pose.get("prop") == "bowl"  # people eat a bowl of rice with chopsticks, not kibble
    if rice:
        arms = "chop_up" if pose.get("mouth") == "open" else "chop"
    bean = sp.get("bean")
    hooks = sp.get("hooks", {})
    g = {"dx": dx, "dy": dy, "sq": sq, "bx": bx, "by": by}

    # tail (behind everything)
    tail = sp.get("tail")
    wag = pose.get("tail", 0)
    if "tail" in hooks:
        hooks["tail"](f, sp, pose, g, wag)
    elif tail == "dino":  # thick and tapering, with a row of spikes
        path = [(21, 29), (23.5, 28.5), (26, 27.5), (28, 26), (29.5, 24.5)]
        mask = set()
        for i, (x, y) in enumerate(path):
            mask |= circle(x + dx + wag * i / 5, Y0 + y + dy, 3 - i * 0.5)
        for i, (x, y) in enumerate(path[1:4]):
            f.part(triangle((x + dx - 1.5, Y0 + y + dy - 1.5), (x + dx + 1.5, Y0 + y + dy - 2), (x + dx + 0.5, Y0 + y + dy - 4.5)), ACC, ACC2)
        f.part(mask, BASE, SHADE)
    elif tail == "striped":
        pts = [(23 + dx, Y0 + 27 + dy), (26 + dx, Y0 + 24 + dy), (27 + dx + wag, Y0 + 20 + dy), (27 + dx + wag, Y0 + 16 + dy)]
        for i, (x, y) in enumerate(pts):
            f.part(circle(x, y, 2.6), ACC if i % 2 else BASE, SHADE if i % 2 == 0 else None)
        f.part(circle(27 + dx + wag, Y0 + 14 + dy, 2.2), DARK)
    elif tail == "curly":
        path = [(23, 28), (25, 27), (27, 25), (28, 22), (27, 20), (25, 20), (25, 22)]
        for x, y in path:
            f.part(circle(x + dx + wag, Y0 + y + dy - 2, 1.4), BASE)
    elif tail == "cat":  # long and thin, curling up at the tip
        path = [(22, 29), (24, 28.5), (26, 27.5), (27.5, 26), (28.5, 24), (29, 22), (29, 20), (28.5, 18.5), (27.5, 17.5)]
        mask = set()
        for i, (x, y) in enumerate(path):
            mask |= circle(x + dx + (wag * i / 8), Y0 + y + dy, 1.9)
        f.part(mask, BASE, SHADE)
    elif tail == "stub":
        f.part(circle(23 + dx, Y0 + 27 + dy, 2), BASE, SHADE)

    # feet and body
    lift = {"stand": (0, 0), "left": (-1, 0), "right": (0, -1), "tuck": (1, 1)}[feet]
    g["lift"] = lift
    if sp.get("kid"):
        kid_body(f, sp, pose, g)
    elif "body" in hooks or sp.get("blob"):  # all one piece, face on the body
        hx, hy = (hooks.get("body") or blob_body)(f, sp, pose, g)
        hy += pose.get("head_dy", 0)
    elif bean:  # a tall jelly bean: stubby legs, a pale face window, a glossy streak
        ty = Y0 + 11 + dy + sq
        body = (circle(bx, ty, 7.5) | rect(bx - 8, ty, bx + 7, Y0 + 23 + dy)
                | ellipse(bx, Y0 + 23 + dy, 7.5 + max(0, sq) * 0.5, 7 - max(0, sq) * 0.5))
        for i, side in enumerate((-1, 1)):
            f.part(ellipse(bx + side * 3.5, Y0 + 30.5 + dy + lift[i], 2.4, 2.2), BASE, SHADE)
        gloss = ellipse(bx - 4.6, Y0 + 20 + dy, 1.1, 2.8) | {(bx + 2, ty - 5), (bx + 3, ty - 5), (bx + 4, ty - 4)}
        f.part(body, BASE, SHADE, light=gloss, light_color=LIGHT)
        if sp.get("speckles"):  # a gourmet jelly bean
            for x, y in sorted(body):
                u, v = x - bx, y - ty
                if ((u * 7 + 3) * (v * 5 + 11) + u * v * 3) % 23 == 0 and f.px[y][x] == BASE and abs(u) + abs(v) > 5:
                    f.set(x, y, ACC)
        hx, hy = bx, ty + pose.get("head_dy", 0)
        if sp.get("face_window", not sp.get("speckles")):
            f.part(ellipse(hx, hy + 1, 5.8, 4.6), INNER, outline=SHADE)
    else:
        for i, side in enumerate((-1, 1)):
            f.part(ellipse(bx + side * 4.5, Y0 + 30.5 + dy + lift[i], 3, 2), BASE, SHADE)
        belly = ellipse(bx, by + 1.5, 4.5, 4) if sp.get("muzzle") or sp.get("faceplate") or sp.get("mask") or sp.get("belly") else None
        f.part(ellipse(bx, by + max(0, sq) * 0.5, 8 + max(0, sq) * 0.5, 6.5 - max(0, sq) * 0.5), BASE, SHADE,
               light=belly, light_color=LIGHT)

    # props held in front of the body
    prop = pose.get("prop")
    if rice:  # a blue-and-white rice bowl, held up a little, the rice heaped over the rim
        f.part({(x, y) for x, y in ellipse(16, Y0 + 25, 5.5, 3.2) if y <= Y0 + 25}, WHITE)
        bowl = (ellipse(16, Y0 + 25, 7, 5.2) - rect(0, 0, W - 1, Y0 + 24)) | rect(13, Y0 + 30, 19, Y0 + 31)
        f.part(bowl, BOWL, light={(x, Y0 + 27) for x in range(0, W, 2)}, light_color=WHITE)
    elif prop == "bowl":
        f.part(ellipse(16, Y0 + 26.5, 6.5, 2.6), FOOD, light={(x, y) for x in range(W) for y in range(H) if (x * 3 + y) % 5 == 0},
               light_color=DARK)
        bowl = (ellipse(16, Y0 + 26.5, 8.5, 5.5) - rect(0, 0, W - 1, Y0 + 26)) | rect(8, Y0 + 26, 23, Y0 + 27)
        f.part(bowl, BOWL, light=rect(10, Y0 + 28, 21, Y0 + 28), light_color=WHITE)
    if prop in ("envelope", "letter"):
        if prop == "envelope":
            x0, y0, x1, y1 = 10 + dx, Y0 + 21 + dy, 21 + dx, Y0 + 28 + dy
            f.part(rect(x0, y0, x1, y1), WHITE)
            for i in range(5):  # flap
                f.set(x0 + 1 + i, y0 + 1 + i, PAPER2)
                f.set(x1 - 1 - i, y0 + 1 + i, PAPER2)
            f.dots([(15 + dx, Y0 + 25 + dy), (16 + dx, Y0 + 25 + dy), (15 + dx, Y0 + 26 + dy), (16 + dx, Y0 + 26 + dy)], RED)
        else:
            x0, y0, x1, y1 = 9 + dx, Y0 + 19 + dy, 22 + dx, Y0 + 29 + dy
            f.part(rect(x0, y0, x1, y1), WHITE, outline=PAPER2)
            for row in (y0 + 2, y0 + 4, y0 + 6):
                for x in range(x0 + 2, x1 - 1 - (3 if row == y0 + 6 else 0)):
                    f.set(x, row, PAPER2)
            f.dots([(x1 - 3, y1 - 2), (x1 - 2, y1 - 2), (x1 - 3, y1 - 1) if False else (x1 - 2, y1 - 3)], RED)

    # arms (in front of the body and props)
    kid = sp.get("kid")
    ax = 8 if kid else 7.5 if not bean else 6.5
    arm_y = Y0 + 23 + dy if kid else by - 1 if not bean else Y0 + sp.get("arm_y", 20) + dy
    sh = sp.get("arm_sh", 5.5 if kid else 6 if not bean else 6.5)  # shoulder distance from the middle
    hands = {
        "down": [(-(16 - ax), 1), (16 - ax, 1)],
        "wave1": [(-(16 - ax), 1), (10, -9)],
        "wave2": [(-(16 - ax), 1), (12, -6)],
        "up": [(-10, -9), (10, -9)],
        "hold": [(-5, 2), (5, 2)],
        "hug": [(3, 4), (-3, 5)] if bean else [(3, -1), (-3, 0)],
        "cup": [(-3, 0), (3, 0)] if not bean else [(-3, 2), (3, 2)],
        "sip": [(-2.5, -1), (2.5, -1)] if bean else [(-2.5, -7), (2.5, -7)],
        "chop": [(-5, 2), (5, -2)],     # one hand on the rice bowl, the other with the chopsticks in the rice
        "chop_up": [(-5, 2), (5, -1)],  # ...and tipped up to the mouth with a bite
    }[arms]
    hand_pts = []
    for side, (hx_, hy_) in zip((-1, 1), hands):
        x0, y0 = bx + side * sh, arm_y - 2
        x1, y1 = bx + hx_, arm_y + hy_
        hand_pts.append((x1, y1))
        steps = max(1, int(math.hypot(x1 - x0, y1 - y0)))
        limb = set()
        for k in range(steps + 1):
            t = k / steps
            limb |= circle(x0 + (x1 - x0) * t, y0 + (y1 - y0) * t, 1.7)
        if kid:  # a sleeve, then the hand
            k = kid_parts(sp)
            if k["sleeves"]:
                f.part(limb, k["top"], k["top_shade"])
            else:
                f.part(limb, BASE, SHADE)
            f.part(circle(x1, y1, 1.9), BASE, SHADE)
        else:
            limb |= circle(x1, y1, 2.3)
            f.part(limb, BASE, SHADE)

    if prop == "pad":  # a game controller, in front of the paws: grips at both ends, a d-pad and two buttons
        x0, y0 = 9 + dx, Y0 + 23 + dy
        pad = rect(x0 + 1, y0, x0 + 12, y0 + 3) | rect(x0, y0 + 1, x0 + 3, y0 + 5) | rect(x0 + 10, y0 + 1, x0 + 13, y0 + 5)
        f.part(pad, EYE, outline=OUT)
        f.fill(rect(x0 + 4, y0, x0 + 9, y0), PAPER2)
        f.dots([(x0 + 2, y0 + 2), (x0 + 3, y0 + 1), (x0 + 3, y0 + 3), (x0 + 4, y0 + 2)], WHITE)
        f.dots([(x0 + 10, y0 + 2), (x0 + 12, y0 + 2)], RED)

    # head
    if kid:
        kid_head(f, sp, pose, g, hx, hy)
    elif "head" in hooks and not bean:
        hooks["head"](f, sp, pose, g, hx, hy)
    elif sp.get("hood") and not bean:
        hood_head(f, sp, pose, g, hx, hy)
    elif not bean:
        ears = sp.get("ears")
        hd = pose.get("head_dx", 0)
        if ears == "round":
            for s in (-1, 1):
                f.part(circle(hx + s * 6.5, hy - 6.5, 3.2), BASE, light=circle(hx + s * 6.5, hy - 6.5, 1.5), light_color=INNER)
        elif ears == "tiny":
            for s in (-1, 1):
                f.part(ellipse(hx + s * 6, hy - 6.5, 2.2, 1.8), SHADE)
        elif ears == "pointy":
            for s in (-1, 1):
                outer = triangle((hx + s * 8.5, hy - 2), (hx + s * 6.5, hy - 11), (hx + s * 2, hy - 6))
                inner = triangle((hx + s * 7, hy - 4), (hx + s * 6.3, hy - 8.5), (hx + s * 3.8, hy - 6))
                f.part(outer, BASE, light=inner, light_color=INNER)
        elif ears == "cat":
            for s in (-1, 1):
                outer = triangle((hx + s * 9.2, hy - 2.5), (hx + s * 6.8, hy - 12.5), (hx + s * 1.8, hy - 7.5))
                inner = triangle((hx + s * 7.6, hy - 4.5), (hx + s * 6.6, hy - 10), (hx + s * 3.8, hy - 7))
                f.part(outer, BASE, light=inner, light_color=INNER)
        elif ears == "side":
            for s in (-1, 1):
                f.part(circle(hx + s * 9, hy + 0.5, 3.4), BASE, light=circle(hx + s * 9, hy + 0.5, 1.8), light_color=INNER)
        if sp.get("head") == "wide":
            head = ellipse(hx, hy + 0.5, 10, 8.5) | rect(round(hx) - 8, round(hy) - 6, round(hx) + 7, round(hy) - 2)
        else:
            head = circle(hx, hy, 9)
        light = None
        if sp.get("muzzle"):
            light = ellipse(hx, hy + 4, 4.5, 3.2)
        if sp.get("snout"):
            light = ellipse(hx, hy + 4.5, 6, 3.5)
        if sp.get("faceplate"):
            light = circle(hx - 3, hy - 0.5, 3.6) | circle(hx + 3, hy - 0.5, 3.6) | ellipse(hx, hy + 3, 5.5, 3.8)
        f.part(head, BASE, SHADE, light=light, light_color=LIGHT)
        if sp.get("mask"):
            for s in (-1, 1):
                m = ellipse(hx + s * 4.5, hy + 0.5, 3.4, 2.6) & head
                f.dots([p for p in m if f.px[p[1]][p[0]] != OUT], DARK)
        if sp.get("whiskers"):
            for s in (-1, 1):
                for wy, slope in ((hy + 2, -1), (hy + 4, 1)):
                    for k in range(3):
                        f.set(round(hx + s * (8 + k)), wy + (slope if k == 2 else 0), DARK)
        if sp.get("bow"):  # a pink bow at the base of her right ear
            bx_, by_ = round(hx) + 6, round(hy) - 8
            bow = ellipse(bx_ - 3.4, by_ + 0.5, 3.4, 2.8) | ellipse(bx_ + 3.6, by_ + 0.5, 3.4, 2.8)
            f.part(bow, ACC, ACC2, light={(bx_ - 4, by_ - 1), (bx_ + 2, by_ - 1)}, light_color=INNER)
            f.fill(rect(bx_ - 1, by_ - 1, bx_ + 1, by_ + 2), OUT)
            f.fill(rect(bx_, by_, bx_, by_ + 1), ACC2)
        if sp.get("scarf"):
            band = rect(round(bx) - 7, by - 6, round(bx) + 6, by - 5)
            f.part(band | rect(round(bx) + 3, by - 5, round(bx) + 5, by - 1), ACC, ACC2, outline=ACC2)

    # face
    eyes = pose.get("eyes", "open")
    look = pose.get("look", (0, 0))
    (hooks.get("eyes") or draw_eyes)(f, sp, hx + look[0], hy, eyes, look)
    if pose.get("blush"):
        bd = 4 if bean else 5 if kid else 6.5
        for s in (-1, 1):
            f.dots([(round(hx + s * bd) - (1 if s < 0 else 0), hy + 2), (round(hx + s * bd) - (0 if s < 0 else -1) - 1, hy + 2)], BLUSH)
    (hooks.get("mouth") or draw_mouth)(f, sp, hx, hy, pose.get("mouth", "smile"))
    if "after" in hooks:
        hooks["after"](f, sp, pose, g, hx, hy)
    if rice:  # the chopsticks, over the hand (and the chin, with a bite of rice up at the mouth)
        rx, ry = round(hand_pts[1][0]), round(hand_pts[1][1])
        up = arms == "chop_up"
        (x0, y0), (x1, y1) = ((rx + 3, ry + 1), (rx - 3, ry - 3)) if up else ((rx + 3, ry - 3), (rx - 3, ry + 3))
        for off in (0, 2):  # two sticks, a pixel apart
            n = max(abs(x1 - x0), abs(y1 - y0))
            f.dots([(round(x0 + (x1 - x0) * k / n) + off, round(y0 + (y1 - y0) * k / n)) for k in range(n + 1)], OUT)
        if up:
            f.part(rect(x1 - 1, y1 - 1, x1 + 1, y1), WHITE)

    # hats
    if sp.get("orange") and not pose.get("hat"):
        ox, oy = round(hx) + (1 if eyes == "closed" else 0), hy - 10
        f.part(circle(ox, oy, 2.7), ACC)
        f.dots([(ox, oy - 3), (ox + 1, oy - 4), (ox + 2, oy - 4)], ACC2)
    if pose.get("hat") == "crown":
        cx, cy = round(hx), g.get("top", (Y0 + 4 + dy + sq) if bean else hy - 9)
        f.part(rect(cx - 4, cy, cx + 3, cy + 2), ACC, outline=ACC2)
        f.dots([(cx - 4, cy - 1), (cx - 4, cy - 2), (cx - 1, cy - 1), (cx - 1, cy - 2), (cx, cy - 1), (cx, cy - 2),
                (cx + 3, cy - 1), (cx + 3, cy - 2)], ACC)
        f.set(cx - 1, cy + 1, RED)
        f.set(cx, cy + 1, RED)
    if pose.get("hat") == "party":
        cx, cy = round(hx), g.get("top", (Y0 + 4 + dy + sq)) + 1 if bean else hy - 8
        cone = triangle((cx - 5.5, cy + 2), (cx + 5.5, cy + 2), (cx, cy - 8))
        f.part(cone, BOWL, light={(x, y) for x, y in cone if (x - y) % 4 < 2}, light_color=ACC, outline=OUT)
        f.part(circle(cx + 0.5, cy - 8, 1.8), RED)

    # Points the firmware hangs props on: head top, eyes, neck, right hand, between the hands.
    top = g.get("top", (Y0 + 4 + dy + sq) if bean else (hy - 8 if sp.get("head") == "wide" else hy - 9))
    ey = hy - (2 if sp.get("head") == "wide" else 0) + (1 if bean or sp.get("hood") else 0)
    eye_l, eye_r = eye_cols(sp, hx + look[0], look[0])
    neck = (bx, hy + 8) if bean else (bx, by - 6)
    (lx_, ly_), (rx_, ry_) = hand_pts
    f.anch = [round(hx), top, eye_l, eye_r, ey - 1 + look[1], neck[0], neck[1], round(rx_), round(ry_),
              round((lx_ + rx_) / 2), round((ly_ + ry_) / 2)]
    return f


# ---------- animations ----------

def animations(sp):
    """Every animation as a list of (pose, milliseconds). Walks face right; the firmware mirrors them for left."""
    looks = [(0, 0), (0, -1), (1, -1), (1, 0), (1, 1), (0, 1), (-1, 1), (-1, 0), (-1, -1)]
    return {
        "idle": [({}, 500), ({"eyes": "closed"}, 120), ({"dy": 0, "squash": 1}, 450), ({}, 400)],
        "walk": [({"feet": "left", "look": (1, 0), "tail": 1}, 140), ({"dy": -1, "look": (1, 0)}, 140),
                 ({"feet": "right", "look": (1, 0), "tail": -1}, 140), ({"dy": -1, "look": (1, 0)}, 140)],
        "happy": [({"squash": 2, "eyes": "happy", "mouth": "open"}, 120), ({"dy": -3, "arms": "up", "eyes": "happy", "mouth": "open"}, 160),
                  ({"dy": -4, "arms": "up", "eyes": "happy", "mouth": "open", "feet": "tuck"}, 160),
                  ({"dy": -2, "arms": "up", "eyes": "happy", "mouth": "smile"}, 120), ({"squash": 1, "eyes": "happy"}, 160)],
        "petted": [({"eyes": "happy", "blush": True, "mouth": "w", "squash": 1}, 300), ({"eyes": "happy", "blush": True, "mouth": "w"}, 300)],
        "wave": [({"arms": "wave1", "mouth": "open"}, 180), ({"arms": "wave2", "mouth": "open"}, 180),
                 ({"arms": "wave1", "mouth": "smile"}, 180), ({"arms": "wave2", "mouth": "smile"}, 260)],
        "sleep": [({"eyes": "closed", "mouth": "flat", "head_dy": 1, "squash": 1}, 900), ({"eyes": "closed", "mouth": "flat", "head_dy": 1, "squash": 2}, 900)],
        "wake": [({"eyes": "closed", "mouth": "open", "arms": "up", "dy": -1}, 500), ({"eyes": "squeeze", "mouth": "open", "arms": "up", "dy": -1}, 500),
                 ({"eyes": "closed", "mouth": "smile"}, 250), ({}, 300)],
        "eat": [({"prop": "bowl", "head_dy": 1, "look": (0, 1), "mouth": "open"}, 220), ({"prop": "bowl", "head_dy": 2, "eyes": "happy", "mouth": "w"}, 220),
                ({"prop": "bowl", "head_dy": 1, "look": (0, 1), "mouth": "open"}, 220), ({"prop": "bowl", "head_dy": 2, "eyes": "happy", "mouth": "smile"}, 220)],
        "carry": [({"prop": "envelope", "arms": "hold", "feet": "left", "look": (1, 0)}, 140), ({"prop": "envelope", "arms": "hold", "dy": -1, "look": (1, 0)}, 140),
                  ({"prop": "envelope", "arms": "hold", "feet": "right", "look": (1, 0)}, 140), ({"prop": "envelope", "arms": "hold", "dy": -1, "look": (1, 0)}, 140)],
        "read": [({"prop": "letter", "arms": "hold", "look": (0, 1), "mouth": "smile"}, 700), ({"prop": "letter", "arms": "hold", "look": (-1, 1), "mouth": "smile"}, 500),
                 ({"prop": "letter", "arms": "hold", "look": (1, 1), "mouth": "smile", "blush": True}, 600), ({"prop": "letter", "arms": "hold", "eyes": "heart", "blush": True, "mouth": "w"}, 900)],
        "love": [({"eyes": "heart", "blush": True, "mouth": "w"}, 350), ({"eyes": "heart", "blush": True, "mouth": "w", "dy": -1}, 350)],
        "shiver": [({"arms": "hug", "eyes": "squeeze", "mouth": "flat", "dx": -1}, 90), ({"arms": "hug", "eyes": "squeeze", "mouth": "flat", "dx": 1}, 90)],
        "sad": [({"eyes": "sad", "mouth": "frown", "squash": 1}, 600), ({"eyes": "sad", "mouth": "frown", "squash": 2}, 600)],
        "party": [({"hat": "party", "arms": "up", "eyes": "happy", "mouth": "open", "dy": -2}, 200), ({"hat": "party", "arms": "down", "eyes": "happy", "mouth": "smile"}, 200)],
        "win": [({"hat": "crown", "arms": "up", "eyes": "happy", "mouth": "open", "dy": -2}, 220), ({"hat": "crown", "arms": "up", "eyes": "happy", "mouth": "smile"}, 220)],
        "look": [({"look": l, "head_dx": l[0], "head_dy": max(0, l[1])}, 0) for l in looks],
        # at a little table (the firmware draws the table and the dish in front)
        "dine": [({"arms": "hold", "head_dy": 1, "look": (0, 1), "mouth": "open"}, 260), ({"arms": "hold", "head_dy": 2, "eyes": "happy", "mouth": "w"}, 260),
                 ({"arms": "hold", "head_dy": 1, "look": (0, 1), "mouth": "open"}, 260), ({"arms": "hold", "head_dy": 1, "eyes": "happy", "mouth": "smile", "blush": True}, 400)],
        # a controller in both paws, eyes on the TV (the firmware turns it to face the screen)
        "game": [({"prop": "pad", "arms": "hold", "look": (1, 0), "mouth": "flat"}, 240), ({"prop": "pad", "arms": "hold", "look": (1, 0), "mouth": "flat", "dy": 1}, 160),
                 ({"prop": "pad", "arms": "hold", "look": (1, -1), "mouth": "open"}, 240), ({"prop": "pad", "arms": "hold", "look": (1, 0), "mouth": "flat", "dy": 1}, 160),
                 ({"prop": "pad", "arms": "hold", "eyes": "happy", "mouth": "open", "dy": -1}, 420)],
        "drink": [({"arms": "cup", "look": (0, 1), "mouth": "smile"}, 450), ({"arms": "sip", "eyes": "closed", "mouth": "flat", "head_dy": -1}, 450),
                  ({"arms": "sip", "eyes": "closed", "mouth": "flat", "head_dy": -1, "dy": -1}, 450),
                  ({"arms": "cup", "eyes": "happy", "mouth": "open", "blush": True}, 650)],
    }


def palette(sp):
    pal = dict(COMMON)
    pal.update({k: v for k, v in sp.items() if isinstance(k, int)})
    return [pal.get(i, (0, 0, 0)) for i in range(16)]


def preview(out_dir: Path):
    from PIL import Image, ImageDraw
    out_dir.mkdir(parents=True, exist_ok=True)
    bg = (43, 29, 58)
    for key, sp in SPECIES.items():
        anims = animations(sp)
        pal = palette(sp)
        rows = list(anims.items())
        cols = max(len(fr) for _, fr in rows)
        S = 4
        cw, chh = W * S + 6, H * S + 6
        img = Image.new("RGB", (100 + cols * cw, len(rows) * chh), bg)
        d = ImageDraw.Draw(img)
        for r, (name, frames) in enumerate(rows):
            d.text((4, r * chh + chh // 2 - 6), name, fill=(230, 220, 240))
            for c, (pose, _) in enumerate(frames):
                fr = draw_pet(sp, pose)
                for y in range(H):
                    for x in range(W):
                        i = fr.px[y][x]
                        if i:
                            d.rectangle([100 + c * cw + x * S, r * chh + y * S, 100 + c * cw + x * S + S - 1, r * chh + y * S + S - 1], fill=pal[i])
        img.save(out_dir / f"{key}.png")
        print(out_dir / f"{key}.png")
    preview_props(out_dir)


def put_prop(img_px, prop, x, y, flip=False):
    w, h, ax, ay, rows = prop
    for r in range(h):
        for c in range(w):
            i = rows[r][c]
            if i:
                xx = x + ((ax - c) if flip else (c - ax))
                img_px[(xx, y + r - ay)] = PROP_PAL[i]


def preview_props(out_dir):
    from PIL import Image, ImageDraw
    props = all_props()
    S = 4
    cases = [("idle", 0, ["santa"]), ("idle", 0, ["witch"]), ("sleep", 0, ["nightcap"]), ("idle", 0, ["party"]),
             ("love", 0, ["hearts"]), ("idle", 0, ["glasses"]), ("walk", 1, ["glasses", "umbrella"]), ("idle", 0, ["scarf"]),
             ("happy", 2, ["umbrella"]), ("drink", 0, ["can"]), ("drink", 1, ["can"]), ("drink", 3, ["can"]),
             ("idle", 0, ["leprechaun"]), ("idle", 0, ["bunny"]), ("idle", 0, ["showgirl"]), ("idle", 0, ["envelope"]),
             ("idle", 0, ["flowers"])]
    keys = list(SPECIES)
    cw, chh = W * S + 8, (H + 8) * S
    img = Image.new("RGB", (len(cases) * cw, len(keys) * chh + 120 * S // 2), (43, 29, 58))
    d = ImageDraw.Draw(img)
    for r, key in enumerate(keys):
        sp = SPECIES[key]
        pal = palette(sp)
        anims = animations(sp)
        for c, (act, fi, what) in enumerate(cases):
            fr = draw_pet(sp, anims[act][fi][0])
            px = {}
            for y in range(H):
                for x in range(W):
                    if fr.px[y][x]:
                        px[(x, y + 8)] = pal[fr.px[y][x]]
            hx, top, el, er, ey, nx, ny, hrx, hry, mx, my = fr.anch
            for wname in what:
                if wname == "glasses":
                    for e in (el, er):
                        for x in range(e - 1, e + 3):
                            for y in range(ey, ey + 3):
                                if not (y == ey + 2 and x in (e - 1, e + 2)):
                                    px[(x, y + 8)] = PROP_PAL[P_BLACK]
                        px[(e, ey + 8)] = PROP_PAL[P_WHITE]
                    for x in range(el + 3, er - 1):
                        px[(x, ey + 8)] = PROP_PAL[P_BLACK]
                elif wname == "umbrella":
                    put_prop(px, props["umbrella"], hx, top + 1 + 8)
                elif wname == "can":
                    put_prop(px, props["can"], mx, my + 8)
                elif wname == "envelope":
                    put_prop(px, props["envelope"], fr.anch[7], fr.anch[8] + 8)
                elif wname == "scarf":
                    if not sp.get("no_scarf"):
                        put_prop(px, props["scarf"], nx, ny + 8)
                else:
                    put_prop(px, props[wname], hx, top + 8)
            for (x, y), col in px.items():
                X, Y = c * cw + x * S, r * chh + y * S
                d.rectangle([X, Y, X + S - 1, Y + S - 1], fill=col)
    # every prop on its own along the bottom
    x = 4
    for name, prop in props.items():
        px = {}
        put_prop(px, prop, prop[2], prop[3])
        for (xx, yy), col in px.items():
            d.rectangle([x + xx * S // 2 * 1, len(keys) * chh + 8 + yy * S // 2, x + xx * S // 2 + 1, len(keys) * chh + 9 + yy * S // 2], fill=col)
        x += prop[0] * S // 2 + 6
    img.save(out_dir / "props.png")
    # skyline
    f = skyline()
    cls = [(0, 0, 0), (120, 90, 130), (70, 60, 100), (95, 85, 125), (255, 214, 120), (255, 80, 170), (80, 230, 255),
           (255, 220, 90), (230, 40, 50), (40, 36, 60), (220, 230, 255), (220, 60, 60), (70, 110, 220), (190, 140, 70),
           (255, 90, 200), (30, 30, 46)]
    sk = Image.new("RGB", (SKY_W * 4, (SKY_ROWS + 4) * 4), (36, 26, 70))
    dd = ImageDraw.Draw(sk)
    for y in range(SKY_ROWS):
        for x in range(SKY_W):
            if f.px[y][x]:
                dd.rectangle([x * 4, y * 4, x * 4 + 3, y * 4 + 3], fill=cls[f.px[y][x]])
    dd.rectangle([0, SKY_ROWS * 4, SKY_W * 4, (SKY_ROWS + 4) * 4], fill=(95, 168, 107))
    sk.save(out_dir / "skyline.png")
    for name, fn in ROOMS.items():
        rf, _, _ = fn()
        day, night = ROOM_PALS[name]
        for tag, pal in (("day", day), ("night", night)):
            im = Image.new("RGB", (ROOM_W * 4, ROOM_H * 4))
            di = ImageDraw.Draw(im)
            for y in range(ROOM_H):
                for x in range(ROOM_W):
                    c = rf.px[y][x]
                    if c:
                        col = pal[c]
                    else:
                        sy = y - SKY_Y0
                        k = f.px[sy][x] if 0 <= sy < SKY_ROWS else 0
                        col = cls[k] if k else ((95, 168, 107) if y >= FLOOR_Y else (110, 160, 230) if tag == "day" else (30, 26, 70))
                    di.rectangle([x * 4, y * 4, x * 4 + 3, y * 4 + 3], fill=col)
            im.save(out_dir / f"room_{name}_{tag}.png")


# ---------- props, decorations and weather icons (drawn by the firmware on top of the pets and the scene) ----------

(P_T, P_OUT, P_WHITE, P_SNOW, P_RED, P_DRED, P_BLACK, P_GREY, P_GREEN, P_DGREEN, P_BROWN, P_ORANGE, P_DORANGE,
 P_YELLOW, P_GOLD, P_PURPLE, P_DPURPLE, P_MAROON, P_DMAROON, P_LMAROON, P_SILVER, P_DSILVER, P_PINK, P_DPINK,
 P_BLUE, P_DBLUE, P_TEAL, P_DTEAL, P_CREAM, P_LBLUE, P_FOOD, P_DFOOD, P_BLINK1, P_BLINK2,
 P_LGREEN, P_LPURPLE, P_MINT, P_DGOLD, P_LPINK) = range(39)

PROP_PAL = [(0, 0, 0), (40, 28, 52), (255, 255, 255), (200, 214, 240), (222, 52, 70), (150, 24, 48), (30, 26, 40),
            (120, 116, 140), (70, 170, 90), (36, 110, 70), (130, 84, 50), (255, 146, 40), (205, 96, 20),
            (255, 214, 70), (215, 160, 30), (130, 74, 180), (80, 42, 120), (122, 22, 44), (80, 12, 30),
            (184, 64, 90), (220, 220, 232), (150, 150, 168), (255, 122, 162), (205, 72, 120), (90, 150, 230),
            (54, 100, 184), (60, 180, 176), (28, 116, 124), (252, 236, 206), (170, 214, 250), (196, 130, 70),
            (150, 95, 50), (255, 70, 90), (255, 214, 70),  # the two blink colors swap at run time
            (130, 214, 120), (196, 166, 236), (150, 232, 196), (170, 118, 20), (255, 196, 214)]


def stripes(mask, fn):
    return {(x, y) for x, y in mask if fn(x, y)}


def heart_shape(x, y):
    return circle(x - 1, y, 1.5) | circle(x + 1, y, 1.5) | triangle((x - 2.6, y + 0.3), (x + 2.6, y + 0.3), (x, y + 3.2))


def cloud_shape(x, y, s=1.0):
    return (circle(x + 1.5 * s, y + 3.5 * s, 2.4 * s) | circle(x + 4.5 * s, y + 2.2 * s, 3.0 * s)
            | circle(x + 7.2 * s, y + 3.8 * s, 2.2 * s) | rect(round(x + 1.5 * s), round(y + 3.5 * s), round(x + 7.5 * s), round(y + 5.5 * s)))


def p_santa():
    f = Frame()
    cone = triangle((5, 10.5), (22, 10.5), (16, 1.5)) | triangle((14, 3), (17.5, 1), (22.5, 7.5)) | triangle((17, 2), (21, 3), (19, 9))
    f.part(cone, P_RED, P_DRED, outline=P_OUT)
    f.part(circle(22.5, 8.5, 2.6), P_WHITE, P_SNOW, outline=P_OUT)
    f.part(rect(4, 10, 22, 13), P_WHITE, P_SNOW, outline=P_OUT)
    return f, (13, 12)


def p_witch():
    f = Frame()
    cone = triangle((9, 11.5), (21, 11.5), (17.5, 1)) | triangle((15.5, 3.5), (18.5, 0.5), (23.5, 4))
    f.part(cone, P_PURPLE, P_DPURPLE, outline=P_OUT)
    f.part(rect(10, 8, 20, 10), P_ORANGE, P_DORANGE, outline=P_OUT)
    f.part(ellipse(15, 12, 12.5, 2.3), P_PURPLE, P_DPURPLE, outline=P_OUT)
    f.fill([(14, 9), (15, 9)], P_YELLOW)
    return f, (15, 12)


def p_nightcap():
    f = Frame()
    cone = triangle((5, 10.5), (22, 10.5), (17, 2)) | triangle((15, 3), (19, 1.5), (25.5, 9)) | triangle((18, 2), (22, 4), (22, 10))
    f.part(cone, P_BLUE, P_DBLUE, light=stripes(cone, lambda x, y: (x + y) % 5 < 2), light_color=P_LBLUE, outline=P_OUT)
    f.part(circle(25, 10, 2.6), P_WHITE, P_SNOW, outline=P_OUT)
    f.part(rect(4, 10, 22, 12), P_LBLUE, P_SNOW, outline=P_OUT)
    return f, (13, 11)


def p_party():
    f = Frame()
    cone = triangle((7.5, 12.5), (18.5, 12.5), (13, 2))
    f.part(cone, P_BLUE, light=stripes(cone, lambda x, y: (x - y) % 4 < 2), light_color=P_YELLOW, outline=P_OUT)
    f.part(circle(13.5, 2, 1.8), P_RED, outline=P_OUT)
    return f, (13, 11)


def p_hearts():
    f = Frame()
    band = (circle(13, 21.5, 10.2) - circle(13, 21.5, 9.0))
    band = {(x, y) for x, y in band if y <= 14}
    f.fill(line(9, 12, 7, 8) | line(17, 12, 19, 8), P_OUT)
    f.part(band, P_PINK, outline=P_DPINK)
    for hx_ in (6, 20):
        f.part(circle(hx_ - 1.3, 4, 2) | circle(hx_ + 1.3, 4, 2) | triangle((hx_ - 3.3, 4.6), (hx_ + 3.3, 4.6), (hx_, 8.4)),
               P_RED, P_DRED, light={(hx_ - 2, 3)}, light_color=P_WHITE, outline=P_OUT)
    return f, (13, 12)


def p_scarf():
    f = Frame()
    band, tail = rect(9, 10, 22, 12), rect(18, 12, 21, 17)
    f.part(band | tail, P_TEAL, P_DTEAL, light=stripes(band | tail, lambda x, y: (x // 2 + (y if y > 12 else 0)) % 3 == 0),
           light_color=P_CREAM, outline=P_OUT)
    return f, (16, 10)


def p_umbrella():  # an umbrella hat: anchored at the head top
    f = Frame()
    canopy = {(x, y) for x, y in ellipse(16, 9.5, 11, 7) if y <= 9}
    canopy -= circle(10.5, 11, 1.6) | circle(16, 11, 1.6) | circle(21.5, 11, 1.6)
    f.part(canopy, P_PINK, P_DPINK, light=stripes(canopy, lambda x, y: ((x - 5) // 4) % 2 == 0), light_color=P_WHITE)
    f.fill([(16, 1), (16, 2)], P_OUT)
    f.fill(rect(16, 10, 16, 13), P_OUT)
    f.fill(rect(13, 13, 19, 14), P_DPINK)
    return f, (16, 14)


def p_can():  # our own soda: a teal can with a heart
    f = Frame()
    f.part(rect(10, 4, 15, 12), P_TEAL, P_DTEAL, light=rect(11, 6, 11, 10), light_color=P_MINT, outline=P_OUT)
    f.fill(rect(11, 5, 14, 5), P_SILVER)
    f.fill([(12, 8), (14, 8), (12, 9), (13, 9), (14, 9), (13, 10)], P_LPINK)
    return f, (12, 8)


# ---- dishes (on a plate, anchored at the plate's bottom middle) and drinks (anchored in the middle) ----

def plate(f, w=11):
    f.part(ellipse(4 + w / 2, 10.5, w / 2 + 0.6, 1.8), P_WHITE, P_SNOW, outline=P_GREY)


def d_sushi():
    f = Frame()
    plate(f)
    for x0 in (5, 9):  # two nigiri: rice with salmon on top
        f.part(rect(x0, 7, x0 + 3, 9), P_WHITE, outline=P_GREY)
        f.part(rect(x0 - 1, 5, x0 + 3, 7), P_ORANGE, outline=P_DORANGE)
        f.dots([(x0, 6), (x0 + 2, 6)], P_CREAM)
    f.part(circle(13.5, 8, 2), P_BLACK)  # a roll: seaweed, rice, salmon
    f.fill(circle(13.5, 8, 1.2), P_WHITE)
    f.set(13, 7, P_ORANGE)
    return f, (9, 12)


def d_tacos():
    f = Frame()
    plate(f, 12)
    for x0 in (5, 10):
        shell = ellipse(x0 + 2.5, 9, 3, 3.2) - rect(0, 0, 30, 7)
        f.part(rect(x0, 6, x0 + 5, 8), P_BROWN)
        f.dots([(x0 + 1, 6), (x0 + 3, 6)], P_GREEN)
        f.dots([(x0 + 2, 6), (x0 + 4, 7)], P_RED)
        f.set(x0 + 1, 7, P_WHITE)
        f.part(shell | rect(x0, 8, x0 + 5, 8), P_GOLD, P_DGOLD, outline=P_DGOLD)
    return f, (10, 12)


def d_mole():
    f = Frame()
    plate(f)
    f.part(ellipse(8, 8, 3.6, 2.4), P_DFOOD, outline=P_BROWN)  # chicken under dark mole
    f.dots([(7, 7), (9, 8), (8, 9), (6, 8)], P_CREAM)  # sesame
    f.part(ellipse(12.6, 8.6, 2.4, 1.6), P_WHITE, outline=P_SNOW)  # rice
    f.dots([(12, 8), (13, 9)], P_ORANGE)
    return f, (9, 12)


def d_butter_chicken():
    f = Frame()
    bowl = ellipse(9, 8.5, 5.2, 3.2) - rect(0, 0, 30, 7)
    f.part(ellipse(9, 7.2, 5, 1.6), P_DORANGE, outline=P_DORANGE)
    f.dots([(7, 7), (10, 7), (12, 7)], P_ORANGE)
    f.dots([(8, 7), (9, 6)], P_CREAM)  # a swirl of cream
    f.set(11, 6, P_GREEN)
    f.part(bowl | rect(4, 7, 14, 8), P_WHITE, P_SNOW, outline=P_GREY)
    return f, (9, 12)


def d_tandoori():
    f = Frame()
    plate(f)
    for x0, y0 in ((5, 6), (9, 7)):  # drumsticks
        f.part(ellipse(x0 + 2, y0 + 1.5, 2.6, 1.8), P_RED, P_DRED, outline=P_DRED)
        f.dots([(x0 + 5, y0 + 2), (x0 + 6, y0 + 2)], P_WHITE)
        f.set(x0 + 1, y0 + 1, P_ORANGE)
    f.part(triangle((12.5, 9.5), (15.5, 9.5), (15.5, 6.5)), P_YELLOW, outline=P_GOLD)  # lemon
    f.dots([(6, 10), (8, 10)], P_PINK)  # onion rings
    return f, (9, 12)


def d_naan():
    f = Frame()
    plate(f)
    naan = ellipse(9, 8, 5.4, 2.4) | ellipse(6, 8.4, 3, 2)
    f.part(naan, P_CREAM, outline=P_DGOLD)
    f.dots([(7, 7), (11, 8), (9, 9), (12, 7)], P_DGOLD)  # char
    f.dots([(8, 8), (10, 7), (6, 8)], P_GREEN)  # garlic and cilantro
    return f, (9, 12)


def d_ramen():
    f = Frame()
    f.part(ellipse(9, 6.6, 5, 1.5), P_GOLD, outline=P_DGOLD)
    f.dots([(6, 6), (8, 7), (10, 6), (12, 7)], P_YELLOW)  # noodles
    f.part(circle(11.5, 5.8, 1.3), P_WHITE)  # egg
    f.set(11, 6, P_ORANGE)
    f.fill(rect(6, 4, 6, 6), P_DGREEN)  # seaweed
    bowl = ellipse(9, 7.6, 5.4, 3.6) - rect(0, 0, 30, 6)
    f.part(bowl | rect(4, 7, 14, 7), P_RED, P_DRED, outline=P_DRED)
    f.dots([(14, 1), (13, 2), (12, 3), (11, 4), (15, 2), (14, 3), (13, 4)], P_BROWN)  # chopsticks
    f.fill(rect(7, 11, 11, 11), P_DRED)
    return f, (9, 12)


def d_pizza():
    f = Frame()
    plate(f)
    slice_ = triangle((5, 5), (5, 10.5), (15, 9))  # a slice lying on the plate, crust on the left
    f.part(slice_, P_YELLOW, outline=P_GOLD)
    f.fill(rect(4, 5, 5, 10), P_DGOLD)
    f.dots([(7, 7), (8, 9), (10, 8), (12, 9)], P_RED)
    return f, (9, 12)


def d_concha():
    f = Frame()
    plate(f)
    top = ellipse(9, 8, 4.6, 3.4) - rect(0, 9, 30, 30)
    f.part(top, P_PINK, outline=P_DPINK)
    for x, y in ((7, 6), (9, 6), (11, 6), (8, 7), (10, 7), (6, 8), (12, 8)):
        f.set(x, y, P_LPINK)
    f.part(rect(5, 9, 13, 10), P_GOLD, outline=P_DGOLD)
    return f, (9, 12)


def d_samosa():
    f = Frame()
    plate(f, 12)
    for x0 in (4, 9):
        f.part(triangle((x0, 10.5), (x0 + 6.5, 10.5), (x0 + 3.2, 6)), P_GOLD, P_DGOLD, outline=P_DGOLD)
        f.set(round(x0 + 3), 8, P_YELLOW)
    f.part(ellipse(14.5, 9.6, 1.6, 1), P_GREEN, outline=P_DGREEN)  # chutney
    return f, (10, 12)


def d_calamari():
    f = Frame()
    plate(f, 12)
    for cx, cy in ((7, 8), (10.5, 7.5), (8.8, 9.6)):  # fried rings
        f.part(circle(cx, cy, 2.1), P_GOLD, P_DGOLD, outline=P_DGOLD)
        f.set(round(cx - 0.5), round(cy - 0.5), P_CREAM)
    f.part(ellipse(14, 8.6, 1.9, 1.4), P_RED, outline=P_DRED)  # marinara
    f.part(triangle((12, 10.5), (15.5, 10.5), (15.5, 7.8)) - circle(14, 8.6, 2), P_YELLOW, outline=P_GOLD)  # lemon
    return f, (10, 12)


def glass(f, fill, dark, x0=8, y0=4, w=5, h=8):
    """A tumbler from the side: the drink, a rim of glass, a highlight."""
    f.part(rect(x0, y0 + 2, x0 + w, y0 + h), fill, dark, outline=P_GREY)
    f.fill(rect(x0 + 1, y0 + 1, x0 + w - 1, y0 + 1), P_SNOW)
    f.set(x0 + 1, y0 + 3, P_WHITE)


def k_cola():  # a glass of cola with ice and a straw
    f = Frame()
    f.fill(line(11, 1, 12, 5), P_RED)
    glass(f, P_DFOOD, P_BROWN)
    f.dots([(10, 7), (11, 9)], P_LBLUE)
    f.dots([(9, 9), (12, 11)], P_CREAM)
    return f, (10, 9)


def k_boba():
    f = Frame()
    f.fill(rect(11, 0, 12, 4), P_PINK)  # a fat straw
    cup = rect(8, 5, 14, 6) | rect(8, 7, 14, 10) | rect(9, 11, 13, 13)
    f.part(cup, P_CREAM, outline=P_GREY)
    f.fill(rect(9, 5, 13, 5), P_SNOW)  # the sealed top
    f.dots([(9, 11), (11, 11), (13, 11), (10, 12), (12, 12), (10, 10), (12, 10)], P_BLACK)  # pearls
    f.set(9, 7, P_WHITE)
    return f, (10, 9)


def k_horchata():
    f = Frame()
    glass(f, P_CREAM, P_SNOW)
    f.dots([(9, 6), (11, 6), (10, 7)], P_BROWN)  # cinnamon
    f.fill(line(12, 2, 13, 6), P_BROWN)  # a cinnamon stick
    return f, (10, 9)


def k_lassi():
    f = Frame()
    glass(f, P_ORANGE, P_DORANGE)
    f.fill(rect(9, 6, 12, 6), P_YELLOW)
    f.dots([(11, 4), (12, 4), (12, 3)], P_GREEN)  # mint
    return f, (10, 9)


def k_chai():
    f = Frame()
    f.part(ellipse(10.5, 12, 4.6, 1.2), P_WHITE, outline=P_GREY)  # saucer
    f.part(rect(8, 7, 13, 11), P_WHITE, P_SNOW, outline=P_GREY)
    f.part(circle(14.5, 9, 1.6) - circle(14.5, 9, 0.6), P_WHITE, outline=P_GREY)  # handle
    f.fill(rect(9, 7, 12, 7), P_FOOD)
    f.dots([(9, 4), (10, 5), (11, 3), (12, 4)], P_SNOW)  # steam
    return f, (10, 9)


def k_jamaica():
    f = Frame()
    glass(f, P_DPINK, P_MAROON)
    f.dots([(10, 7), (11, 9)], P_LPINK)
    f.part(circle(13, 4.5, 1.4), P_LGREEN)  # lime
    return f, (10, 9)


def k_cocoa():
    f = Frame()
    f.part(rect(8, 6, 13, 12), P_RED, P_DRED, outline=P_DRED)
    f.part(circle(14.5, 9, 1.8) - circle(14.5, 9, 0.7), P_RED, outline=P_DRED)
    f.fill(rect(9, 6, 12, 6), P_BROWN)
    f.dots([(9, 5), (11, 5), (10, 4)], P_WHITE)  # marshmallows
    return f, (10, 9)


def p_table():  # a little table with a checked cloth, for meals (the dish sits on top)
    f = Frame()
    f.part(ellipse(12, 5, 11, 2.2), P_WHITE, P_SNOW, outline=P_GREY)
    cloth = rect(2, 5, 22, 9)
    f.part(cloth, P_WHITE, outline=P_DRED)
    for x, y in cloth:
        if 2 < x < 22 and 5 < y < 9 and ((x // 2) + (y // 2)) % 2 == 0:
            f.set(x, y, P_RED)
    f.fill(rect(5, 10, 6, 14), P_BROWN)
    f.fill(rect(18, 10, 19, 14), P_BROWN)
    return f, (12, 4)


def p_bowl():
    f = Frame()
    f.part(ellipse(16, 8.5, 6.5, 2.6), P_FOOD, light={(x, y) for x in range(W) for y in range(H) if (x * 3 + y) % 5 == 0},
           light_color=P_DFOOD)
    bowl = (ellipse(16, 8.5, 8.5, 5.5) - rect(0, 0, W - 1, 8)) | rect(8, 8, 23, 9)
    f.part(bowl, P_BLUE, light=rect(10, 10, 21, 10), light_color=P_WHITE)
    return f, (16, 14)


def p_bento():
    """A bento box with the lid off, for when a person is out (instead of the bowl of kibble)."""
    f = Frame()
    f.part(rect(7, 4, 24, 13), P_RED, P_DRED, outline=P_OUT)  # the box
    f.fill(rect(8, 11, 23, 12), P_DRED)  # its front side
    f.fill(rect(8, 5, 15, 10), P_WHITE)  # rice, with a pickled plum in the middle
    f.dots([(9, 6), (14, 9), (13, 5), (9, 10)], P_SNOW)
    f.fill(rect(11, 7, 12, 8), P_RED)
    f.fill(rect(16, 5, 16, 10), P_DRED)  # the divider
    f.fill(rect(17, 5, 23, 6), P_YELLOW)  # rolled omelet
    f.fill(rect(17, 7, 23, 7), P_GOLD)
    f.fill(rect(17, 8, 19, 10), P_GREEN)  # broccoli
    f.dots([(17, 10), (19, 8), (18, 9)], P_DGREEN)
    f.fill(rect(20, 8, 23, 10), P_DORANGE)  # fried chicken
    f.dots([(21, 9), (23, 10), (22, 8)], P_BROWN)
    return f, (16, 14)


def p_tree():
    f = Frame()
    f.part(rect(14, 22, 17, 25), P_BROWN, outline=P_OUT)
    for top, half, base in ((10, 12, 21), (6, 10, 15), (2, 7, 10)):
        t = triangle((16, top), (16 - half, base + 0.5), (16 + half, base + 0.5))
        f.part(t, P_GREEN, P_DGREEN, outline=P_OUT)
    for i, (x, y) in enumerate([(13, 8), (18, 9), (11, 13), (16, 12), (20, 14), (9, 19), (14, 17), (19, 19), (23, 19), (16, 20)]):
        f.set(x, y, P_BLINK1 if i % 2 else P_BLINK2)
    f.fill([(16, 0), (15, 1), (16, 1), (17, 1), (16, 2)], P_YELLOW)
    return f, (16, 25)


def p_gifts():
    f = Frame()
    f.part(rect(2, 5, 11, 13), P_RED, P_DRED, outline=P_OUT)
    f.fill(rect(6, 6, 7, 12) | rect(3, 9, 10, 9), P_YELLOW)
    f.fill([(5, 4), (5, 3), (8, 4), (8, 3), (6, 4), (7, 4)], P_YELLOW)
    f.part(rect(11, 8, 19, 13), P_BLUE, P_DBLUE, outline=P_OUT)
    f.fill(rect(15, 9, 15, 12) | rect(12, 10, 18, 10), P_WHITE)
    return f, (10, 13)


def p_pumpkin():
    f = Frame()
    f.part(rect(10, 1, 11, 4), P_DGREEN, outline=P_OUT)
    body = ellipse(10.5, 8.5, 8, 5.5)
    f.part(body, P_ORANGE, P_DORANGE, light=stripes(body, lambda x, y: x in (6, 15)), light_color=P_DORANGE, outline=P_OUT)
    f.fill([(7, 7), (8, 7), (8, 6), (13, 7), (14, 7), (13, 6)], P_BLINK2)  # eyes
    f.fill([(7, 10), (8, 11), (9, 10), (10, 11), (11, 10), (12, 11), (13, 10), (14, 10)], P_BLINK2)  # grin
    return f, (10, 13)


def p_cake():
    f = Frame()
    f.part(rect(2, 8, 18, 13), P_CREAM, P_SNOW, light=rect(3, 9, 17, 9), light_color=P_PINK, outline=P_OUT)
    f.part(rect(5, 4, 15, 8), P_PINK, P_DPINK, light=rect(6, 5, 14, 5), light_color=P_WHITE, outline=P_OUT)
    for x in (7, 10, 13):
        f.fill([(x, 2), (x, 3)], P_BLUE)
        f.set(x, 1, P_BLINK2)
    return f, (10, 13)


def p_bat(up):
    f = Frame()
    f.part(circle(6, 3, 1.6), P_BLACK, outline=P_BLACK)
    wings = [(1, 1), (2, 2), (3, 2), (4, 3), (8, 3), (9, 2), (10, 2), (11, 1)] if up else \
            [(1, 5), (2, 4), (3, 4), (4, 3), (8, 3), (9, 4), (10, 4), (11, 5)]
    f.fill(wings, P_BLACK)
    f.fill([(5, 3), (7, 3)], P_YELLOW)
    return f, (6, 3)


def p_leprechaun():  # St. Patrick's Day: a green top hat with a gold buckle and a shamrock
    f = Frame()
    f.part(rect(9, 1, 20, 10), P_GREEN, P_DGREEN, light=rect(10, 2, 10, 6), light_color=P_LGREEN, outline=P_OUT)
    f.fill(rect(10, 7, 19, 8), P_BLACK)
    f.fill(rect(13, 6, 16, 9) - rect(14, 7, 15, 8), P_GOLD)
    f.part(ellipse(14.5, 11, 10.5, 1.9), P_GREEN, P_DGREEN, outline=P_OUT)
    f.fill([(18, 3), (19, 3), (18, 4), (19, 4), (17, 4), (18, 5)], P_LGREEN)
    return f, (14, 11)


def p_bunny():  # Easter: bunny ears on a headband
    f = Frame()
    for cx, lean in ((9.5, -1), (19.5, 1)):
        ear = set()
        for k in range(10):
            ear |= ellipse(cx + lean * k * 0.28, 10.5 - k * 0.95, 3.1, 2.6)
        f.part(ear, P_WHITE, P_SNOW, outline=P_OUT)
        for k in range(2, 8):
            f.fill(ellipse(cx + lean * k * 0.28, 10.5 - k * 0.95, 1.1, 1.3), P_LPINK)
    f.part(rect(5, 10, 24, 12), P_PINK, P_DPINK, outline=P_OUT)
    return f, (14, 11)


def feather(x0, y0, x1, y1, r):
    s = set()
    for k in range(11):
        t = k / 10
        s |= circle(x0 + (x1 - x0) * t, y0 + (y1 - y0) * t, max(0.7, r * (0.45 + 0.55 * math.sin(math.pi * min(1.0, t * 1.2)))))
    return s


def p_showgirl():  # Vegas: a feathered showgirl headdress with jewels
    f = Frame()
    for i, ang in enumerate((-66, 66, -34, 34, 0)):
        a = math.radians(ang)
        ln = 12.5 if ang == 0 else 11.5 if abs(ang) < 50 else 9.5
        plume = feather(15, 10, 15 + ln * math.sin(a), 10 - ln * math.cos(a), 3.3)
        pink = i % 2 == 0
        f.part(plume, P_PINK if pink else P_WHITE, P_DPINK if pink else P_LPINK,
               light=stripes(plume, lambda x, y, a=a: round((x - 15) * math.cos(a) + (y - 10) * math.sin(a)) == 0),
               light_color=P_WHITE if pink else P_PINK, outline=P_OUT)
    f.part(rect(8, 9, 22, 12), P_GOLD, P_DGOLD, outline=P_OUT)
    f.fill([(11, 10), (19, 10)], P_RED)
    f.fill([(14, 10), (15, 10), (14, 11), (15, 11)], P_LBLUE)
    return f, (15, 11)


def p_flowers():  # Dia de Muertos: a marigold flower crown
    f = Frame()
    f.fill({(x, y) for x, y in ellipse(14.5, 12, 10, 3) - ellipse(14.5, 13, 8.5, 2.6) if y <= 11}, P_DGREEN)
    for i, (x, y) in enumerate(((5.5, 10), (9, 8.2), (12.8, 7.4), (16.6, 7.4), (20.4, 8.2), (24, 10))):
        c, sh = ((P_ORANGE, P_DORANGE), (P_PINK, P_DPINK), (P_YELLOW, P_GOLD), (P_RED, P_DRED))[i % 4]
        f.part(circle(x, y, 2.2), c, sh, outline=P_OUT)
        f.set(int(x), int(y) - 1, P_YELLOW if c != P_YELLOW else P_ORANGE)
    f.fill([(7, 11), (11, 10), (18, 10), (22, 11)], P_GREEN)
    return f, (14, 11)


def p_diyas():  # Diwali: three clay oil lamps with flickering flames
    f = Frame()
    for cx in (5, 14, 23):
        bowl = (ellipse(cx, 6, 4.4, 4.6) - rect(0, 0, 31, 5)) | triangle((cx + 1, 6), (cx + 5.8, 5), (cx + 3, 8.5))
        f.part(bowl, P_ORANGE, P_DORANGE, outline=P_OUT)
        f.fill(rect(cx - 2, 6, cx + 2, 6), P_GOLD)
        fx = cx + 4
        f.fill([(fx, 1), (fx, 2), (fx - 1, 3), (fx, 3), (fx + 1, 3), (fx - 1, 4), (fx, 4), (fx + 1, 4)], P_BLINK2)
        f.fill([(fx, 3), (fx, 4)], P_WHITE)
        f.set(fx, 0, P_BLINK1)
    return f, (14, 11)


def p_marigolds():  # cempasuchil on the grass
    f = Frame()
    for x, y, c in ((3, 6, P_ORANGE), (9, 4, P_YELLOW), (15, 6, P_ORANGE), (21, 5, P_GOLD), (12, 8, P_ORANGE)):
        f.fill(line(x, y + 2, x, 11), P_DGREEN)
        f.part(circle(x + 0.5, y + 0.5, 2.3), c, P_DORANGE, light={(x, y)}, light_color=P_YELLOW, outline=P_DORANGE)
    return f, (12, 11)


def p_papel():  # papel picado: a string of cut-paper flags
    f = Frame()
    f.fill(line(0, 1, 31, 1), P_OUT)
    for i, c in enumerate((P_PINK, P_ORANGE, P_GREEN, P_BLUE, P_PURPLE)):
        x0 = 1 + i * 6
        flag = rect(x0, 2, x0 + 4, 8) - {(x0 + 2, 8)}
        holes = {(x0 + 1, 4), (x0 + 3, 4), (x0 + 2, 5), (x0 + 1, 6), (x0 + 3, 6)}
        f.fill(flag - holes, c)
    return f, (0, 0), (0, 0, 31, 8)


def p_pinata():  # Las Posadas: a star pinata on a string
    f = Frame()
    f.fill(rect(11, 0, 11, 3), P_OUT)
    cx, cy = 11.5, 12.5
    colors = (P_PINK, P_ORANGE, P_GREEN, P_LBLUE, P_PURPLE, P_RED, P_YELLOW)
    for k in range(7):
        a = k * 2 * math.pi / 7 + 0.45
        dx, dy = math.cos(a), math.sin(a)
        tip = triangle((cx + dx * 2.5 - dy * 3.8, cy + dy * 2.5 + dx * 3.8), (cx + dx * 2.5 + dy * 3.8, cy + dy * 2.5 - dx * 3.8),
                       (cx + dx * 10.5, cy + dy * 10.5))
        f.part(tip, colors[k], outline=P_OUT)
    f.part(circle(cx, cy, 3.6), P_YELLOW, P_GOLD, light={(10, 11)}, light_color=P_WHITE, outline=P_OUT)
    return f, (11, 0)


def p_envelope():  # a letter in the pet's paws
    f = Frame()
    f.part(rect(1, 1, 11, 8), P_WHITE, P_SNOW, outline=P_OUT)
    f.fill(line(2, 2, 6, 5) | line(10, 2, 6, 5), P_SILVER)
    f.fill([(5, 5), (7, 5), (5, 6), (6, 6), (7, 6), (6, 7)], P_RED)
    return f, (6, 5)


def p_eggs():
    f = Frame()
    for cx, cy, base, band in ((5, 9, P_LBLUE, P_PINK), (19, 9, P_MINT, P_YELLOW), (12, 8, P_YELLOW, P_LPURPLE)):
        e = ellipse(cx, cy + 0.8, 3.4, 3.6) | ellipse(cx, cy - 0.8, 2.7, 3.8)
        f.part(e, base, light=stripes(e, lambda x, y, c=cy: y == c or (y == c + 2 and x % 2 == 0)), light_color=band,
               outline=P_OUT)
    return f, (12, 13)


def shamrock(f, x, y):
    f.fill(line(x, y + 2, x + 1, y + 5), P_DGREEN)
    for dx, dy in ((-1.9, 0.4), (1.9, 0.4), (0, -1.7)):
        f.part(circle(x + 0.5 + dx, y + 0.5 + dy, 1.9), P_GREEN, outline=P_DGREEN)
    f.fill([(x - 2, y), (x, y - 2), (x + 2, y)], P_LGREEN)


def p_clover():  # shamrocks in the grass
    f = Frame()
    for x, y in ((4, 7), (12, 4), (19, 7)):
        shamrock(f, x, y)
    return f, (12, 12)


def p_potgold():
    f = Frame()
    for x, y in ((5, 3), (8, 2), (11, 3), (7, 4), (10, 4), (13, 4), (4, 5)):
        f.part(circle(x + 0.5, y + 0.5, 1.6), P_YELLOW, P_GOLD, outline=P_DGOLD)
    f.part(ellipse(9, 9.5, 7, 4.5) - rect(0, 0, 20, 5), P_BLACK, outline=P_OUT)
    f.part(rect(2, 5, 16, 6), P_GREY, outline=P_OUT)
    f.fill([(4, 13), (5, 13), (13, 13), (14, 13)], P_OUT)
    return f, (9, 13)


def p_lantern():  # Lunar New Year: a red paper lantern, hung from the top of its string
    f = Frame()
    f.fill(rect(7, 0, 7, 2), P_OUT)
    f.part(rect(4, 3, 10, 4), P_GOLD, outline=P_DGOLD)
    body = ellipse(7.5, 10, 6.5, 5.5)
    f.part(body, P_RED, P_DRED, light=stripes(body, lambda x, y: x in (4, 7, 10)), light_color=P_DRED, outline=P_OUT)
    f.part(rect(4, 15, 10, 16), P_GOLD, outline=P_DGOLD)
    f.fill(rect(6, 17, 8, 21), P_RED)
    f.fill([(7, 9), (6, 10), (7, 10), (8, 10), (7, 11)], P_YELLOW)
    return f, (7, 0)


def p_petbed(front):
    """The bedroom's pet bed. The front (a blanket and the near rim) is drawn again over a sleeping pet."""
    f = Frame(42, 24)
    outer, inner = ellipse(21, 16.5, 20, 7.5), ellipse(21, 15, 15, 4.5)
    if front:
        blanket = rect(8, 7, 34, 19) | circle(11, 8, 3.2) | circle(31, 8, 3.2) | rect(11, 5, 31, 7)
        f.part(blanket, P_PINK, P_DPINK, light=stripes(blanket, lambda x, y: x % 5 == 0 or y % 4 == 1), light_color=P_LPINK,
               outline=P_OUT)
        f.fill(rect(10, 6, 32, 7) - {(10, 6), (32, 6)}, P_WHITE)
        rim = {(x, y) for x, y in outer if y >= 18}
        f.part(rim, P_LPURPLE, P_PURPLE, light={(x, y) for x, y in rim if y == 19}, light_color=P_WHITE, outline=P_OUT)
    else:
        f.part(outer, P_LPURPLE, P_PURPLE, outline=P_OUT)
        f.part(inner, P_CREAM, P_SNOW, light={(x, y) for x, y in inner if (x + y) % 4 == 0}, light_color=P_LPINK)
    return f, (21, 23), (0, 0, 41, 23)


def p_seven():
    f = Frame()
    f.part(rect(2, 1, 12, 4) | triangle((8.5, 4), (12.5, 4), (6.5, 14)) | triangle((8.5, 4), (6.5, 14), (3.5, 14)), P_RED, P_DRED,
           outline=P_OUT)
    return f, (7, 7), (1, 0, 13, 15)


def p_cherry():
    f = Frame()
    f.fill(line(4, 9, 8, 2) | line(11, 9, 8, 2), P_DGREEN)
    f.part(ellipse(10, 3, 3, 1.6), P_GREEN, outline=P_DGREEN)
    for x in (4, 11):
        f.part(circle(x + 0.5, 11.5, 3), P_RED, P_DRED, light={(x - 1, 10)}, light_color=P_WHITE, outline=P_OUT)
    return f, (7, 7), (0, 0, 15, 15)


def p_bell():
    f = Frame()
    f.part(circle(8, 5.5, 4.5) | rect(4, 6, 11, 11) | rect(2, 11, 13, 12), P_YELLOW, P_GOLD, light=rect(5, 4, 5, 9),
           light_color=P_WHITE, outline=P_OUT)
    f.part(circle(8, 14, 1.6), P_GOLD, outline=P_OUT)
    f.fill([(7, 0), (8, 0)], P_OUT)
    return f, (7, 7), (0, 0, 15, 15)


def p_star():
    f = Frame()
    pts = [(8 + (7.5 if k % 2 == 0 else 3.2) * math.sin(k * math.pi / 5), 8.5 - (7.5 if k % 2 == 0 else 3.2) * math.cos(k * math.pi / 5))
           for k in range(10)]
    shape = set()
    for k in range(10):
        shape |= triangle((8, 8.5), pts[k], pts[(k + 1) % 10])
    f.part(shape, P_YELLOW, P_GOLD, light={(6, 6), (7, 6), (6, 7)}, light_color=P_WHITE, outline=P_OUT)
    return f, (7, 7), (0, 0, 15, 15)


def p_heart():
    f = Frame()
    f.part(circle(5, 5, 3.6) | circle(11, 5, 3.6) | triangle((1.4, 6.5), (14.6, 6.5), (8, 14.5)), P_RED, P_DRED,
           light={(4, 3), (3, 4)}, light_color=P_WHITE, outline=P_OUT)
    return f, (7, 7), (0, 0, 15, 15)


def icon(draw):
    f = Frame()
    draw(f)
    return f, (0, 0), (0, 0, 11, 11)


def i_sun(f, x=6, y=6, r=3.3):
    f.fill([(x, y - 6), (x, y - 5), (x, y + 5), (x - 6, y), (x - 5, y), (x + 5, y), (x - 4, y - 4), (x + 4, y - 4), (x - 4, y + 4), (x + 4, y + 4)], P_YELLOW)
    f.part(circle(x + 0.5, y + 0.5, r), P_YELLOW, P_GOLD, light={(x - 1, y - 1)}, light_color=P_WHITE)


def i_moon(f, x=6, y=6, r=4.6):
    f.part(circle(x, y, r) - circle(x + 2.6, y - 1.4, r - 0.8), P_CREAM, P_SILVER)


def i_cloud(f, x=1, y=3, body=P_WHITE, shade=P_SNOW):
    f.part(cloud_shape(x, y), body, shade)


ICONS = {
    "sun": lambda f: i_sun(f),
    "moon": lambda f: i_moon(f),
    "partly_day": lambda f: (i_sun(f, 4, 4, 2.6), i_cloud(f, 2, 5)),
    "partly_night": lambda f: (i_moon(f, 4, 4, 3.6), i_cloud(f, 2, 5)),
    "cloud": lambda f: (i_cloud(f, 2, 1, P_SNOW, P_DSILVER), i_cloud(f, 1, 5)),
    "rain": lambda f: (i_cloud(f, 1, 0, P_SILVER, P_DSILVER), f.fill([(3, 9), (2, 10), (6, 9), (5, 10), (9, 9), (8, 10)], P_BLUE)),
    "snow": lambda f: (i_cloud(f, 1, 0, P_WHITE, P_SNOW), f.fill([(3, 9), (6, 10), (9, 9), (4, 11), (8, 11)], P_WHITE)),
    "storm": lambda f: (i_cloud(f, 1, 0, P_GREY, P_BLACK), f.fill([(6, 7), (5, 8), (5, 9), (6, 9), (5, 10), (4, 11)], P_YELLOW)),
    "fog": lambda f: f.part(rect(1, 2, 10, 3) | rect(2, 6, 11, 7) | rect(0, 10, 9, 11), P_SILVER),
}

PROPS = {
    "santa": p_santa, "witch": p_witch, "nightcap": p_nightcap, "party": p_party, "hearts": p_hearts,
    "scarf": p_scarf, "umbrella": p_umbrella, "can": p_can, "bowl": p_bowl, "bento": p_bento, "tree": p_tree, "gifts": p_gifts,
    "pumpkin": p_pumpkin, "cake": p_cake, "bat1": lambda: p_bat(True), "bat2": lambda: p_bat(False),
    "leprechaun": p_leprechaun, "bunny": p_bunny, "showgirl": p_showgirl, "envelope": p_envelope, "eggs": p_eggs,
    "clover": p_clover, "potgold": p_potgold, "lantern": p_lantern, "petbed_back": lambda: p_petbed(False),
    "petbed_front": lambda: p_petbed(True), "sl_seven": p_seven, "sl_cherry": p_cherry, "sl_bell": p_bell,
    "sl_star": p_star, "sl_heart": p_heart, "flowers": p_flowers, "diyas": p_diyas, "marigolds": p_marigolds,
    "papel": p_papel, "pinata": p_pinata, "table": p_table,
    "d_sushi": d_sushi, "d_tacos": d_tacos, "d_mole": d_mole, "d_butter_chicken": d_butter_chicken,
    "d_tandoori": d_tandoori, "d_naan": d_naan, "d_ramen": d_ramen, "d_pizza": d_pizza, "d_concha": d_concha,
    "d_samosa": d_samosa, "d_calamari": d_calamari, "k_cola": k_cola, "k_boba": k_boba, "k_horchata": k_horchata, "k_lassi": k_lassi,
    "k_chai": k_chai, "k_jamaica": k_jamaica, "k_cocoa": k_cocoa,
}


def all_props():
    """name -> (w, h, ax, ay, rows of palette indices)"""
    out = {}
    items = [(k, fn()) for k, fn in PROPS.items()] + [("icon_" + k, icon(fn)) for k, fn in ICONS.items()]
    for name, res in items:
        f, (ax, ay) = res[0], res[1]
        if len(res) > 2:
            x0, y0, x1, y1 = res[2]
        else:
            pts = [(x, y) for y in range(f.h) for x in range(f.w) if f.px[y][x]]
            x0, x1 = min(x for x, _ in pts), max(x for x, _ in pts)
            y0, y1 = min(y for _, y in pts), max(y for _, y in pts)
        rows = [[f.px[y][x] for x in range(x0, x1 + 1)] for y in range(y0, y1 + 1)]
        out[name] = (x1 - x0 + 1, y1 - y0 + 1, ax - x0, ay - y0, rows)
    return out


# ---------- the Las Vegas skyline (classes; the firmware colors them for the time of day) ----------

SKY_W, SKY_Y0, SKY_ROWS = 160, 16, 97  # logical pixels; rows 16..112, the grass starts at 113
(S_T, S_MTN, S_BLD, S_LIT, S_WIN, S_NEON_P, S_NEON_C, S_NEON_Y, S_RED, S_GLASS, S_WHEEL, S_TUR_R, S_TUR_B, S_GOLD,
 S_RIM, S_SPHERE) = range(16)
SKY_NAMES = ["T", "MTN", "BLD", "LIT", "WIN", "NEON_P", "NEON_C", "NEON_Y", "RED", "GLASS", "WHEEL", "TUR_R", "TUR_B",
             "GOLD", "RIM", "SPHERE"]
BEAM_X, BEAM_Y = 32, 88          # the Luxor's apex; the firmware draws its beam up from here
SPHERE_X, SPHERE_Y, SPHERE_R = 121.5, 95.5, 10.5  # the firmware draws the Sphere's pictures here
# The High Roller and the Sphere sit below row 73, in the animated band, so their lights can move.


def skyline():
    """South to north, seen from the east with the mountains behind: Excalibur, the Luxor, Paris,
    the High Roller, the Sphere, the Wynn and the Strat."""
    f = Frame(SKY_W, SKY_ROWS)
    B = SKY_ROWS  # first row below the skyline

    def R(ly):  # logical screen row -> skyline row
        return ly - SKY_Y0

    for x in range(SKY_W):  # mountains (Spring Mountains / Red Rock)
        h = 9 + 4 * math.sin(x / 13.0) + 3 * math.sin(x / 5.3 + 1) + 1.5 * math.sin(x / 2.7)
        f.fill(rect(x, round(B - h), x, B - 1), S_MTN)

    def tower(x0, x1, top, win=True, kind=S_BLD):
        top = R(top)
        f.fill(rect(x0, top, x1, B - 1), kind)
        f.fill(rect(x1, top, x1, B - 1), S_LIT)
        if win:
            for y in range(top + 3, B - 2, 3):
                for x in range(x0 + 2, x1 - 1, 2):
                    f.set(x, y, S_WIN)

    # Luxor (behind Excalibur)
    f.fill(triangle((13.5, B), (32.5, B), (32.5, R(88))), S_GLASS)
    f.fill(triangle((32.5, B), (51.5, B), (32.5, R(88))), S_BLD)
    f.set(32, R(88), S_NEON_Y)
    # Excalibur
    f.fill(rect(0, R(102), 12, B - 1), S_BLD)
    for x in range(1, 12, 2):
        f.set(x, R(105), S_WIN)
        f.set(x, R(108), S_WIN)
    for x0, x1, top, roof in ((1, 3, 98, S_TUR_R), (5, 8, 95, S_TUR_B), (10, 12, 98, S_NEON_Y)):
        f.fill(rect(x0, R(top), x1, R(101)), S_BLD)
        f.fill(triangle((x0 - 0.5, R(top) + 0.5), (x1 + 1.5, R(top) + 0.5), ((x0 + x1 + 1) / 2, R(top) - 5)), roof)
    tower(50, 56, 100)
    # Paris: its hotel behind, then the tower
    tower(67, 77, 80)
    f.fill(rect(68, R(84), 68, R(104)), S_NEON_P)
    for y in range(R(70), B):
        w = 0.6 + ((y - R(70)) / (B - R(70))) ** 1.8 * 8
        f.fill({(round(62 - w), y), (round(62 + w), y)}, S_BLD)
    f.fill(rect(58, R(88), 66, R(89)) | rect(56, R(100), 68, R(101)) | rect(62, R(65), 62, R(70)), S_BLD)
    f.set(62, R(65), S_NEON_Y)
    # High Roller: A-frame legs, cable spokes, a lit rim and glass cabins outside it
    cx, cy, r = 94, R(92), 15.5
    tower(78, 110, 106)
    for x0, x1 in ((94, 85), (95, 86), (94, 103), (93, 102)):
        f.fill(line(x0, cy, x1, B - 1), S_BLD)
    for k in range(14):
        a = k * math.pi / 7 + 0.2
        f.fill(line(cx, cy, cx + (r - 1.5) * math.cos(a), cy + (r - 1.5) * math.sin(a)), S_LIT)
    f.fill(circle(cx + 0.5, cy + 0.5, r) - circle(cx + 0.5, cy + 0.5, r - 1.3), S_RIM)
    for k in range(16):
        a = k * math.pi / 8
        px, py = round(cx + (r + 1) * math.cos(a)), round(cy + (r + 1) * math.sin(a))
        f.fill(rect(px, py, px + 1, py + 1), S_WHEEL)
    f.fill(circle(cx + 0.5, cy + 0.5, 2.2), S_WHEEL)
    # the Sphere (a dark disc here; the firmware plays pictures on it) on its plaza
    tower(106, 113, 84)
    f.fill(rect(107, R(88), 112, R(88)), S_NEON_Y)
    f.fill(rect(112, R(105), 131, B - 1), S_BLD)
    f.fill(circle(SPHERE_X, R(SPHERE_Y), SPHERE_R), S_SPHERE)
    # the Wynn: a curved bronze tower
    f.fill(rect(132, R(66), 141, B - 1) | ellipse(136.5, R(66), 5, 3), S_GOLD)
    for y in range(R(68), B - 1, 2):
        f.fill(rect(133, y, 140, y), S_LIT)
    # the Strat: tripod legs, a slim shaft, the pod with its neon ring, the Big Shot mast
    tower(141, 159, 104)
    f.fill(line(150, R(92), 144, B - 1) | line(150, R(94), 145, B - 1)
           | line(152, R(92), 158, B - 1) | line(152, R(94), 157, B - 1), S_BLD)
    f.fill(rect(150, R(44), 152, B - 1), S_BLD)
    f.fill(rect(152, R(44), 152, B - 1), S_LIT)
    f.fill(rect(149, R(43), 153, R(43)) | rect(147, R(42), 155, R(42)) | rect(145, R(41), 157, R(41)), S_BLD)
    f.fill(rect(144, R(38), 158, R(40)), S_BLD)
    f.fill(rect(144, R(39), 158, R(39)), S_NEON_C)
    f.fill(rect(146, R(36), 156, R(37)) | rect(148, R(34), 154, R(35)), S_BLD)
    f.fill([(x, R(37)) for x in range(147, 156, 2)] + [(x, R(40)) for x in range(145, 158, 2)], S_WIN)
    f.fill(rect(151, R(19), 151, R(33)), S_BLD)
    f.fill(rect(150, R(26), 152, R(27)), S_LIT)
    f.set(151, R(18), S_RED)
    return f


# ---------- other cities (asset pack): the same 160x97 class image as the Vegas skyline ----------
# Each city draws its skyline in the skyline classes and can recolor any class (CITY_COLORS:
# class -> (rgb, day, night): by day the color mixed into the horizon haze by `day`, at night into
# the dark by `night`). Flags: CF_PETALS (cherry petals drift down), CF_SPARKLE (the gold class
# twinkles for the first five minutes of each hour after dark). A wheel drawn in S_RIM gets the
# holiday lights at night, like the High Roller. "beam" is a light pointing up from (x, ly).

CF_PETALS, CF_SPARKLE = 1, 2


def city_frame():
    return Frame(SKY_W, SKY_ROWS)


def R(ly):
    return ly - SKY_Y0


SB = SKY_ROWS  # first skyline row below the skyline (logical row 113)


def ridge(f, base, parts, kind=S_MTN, x0=0, x1=SKY_W):
    """A ridge line: base height plus sines [(amp, period, phase)]."""
    for x in range(x0, x1):
        h = base + sum(a * math.sin(x / p + ph) for a, p, ph in parts)
        f.fill(rect(x, round(SB - h), x, SB - 1), kind)


def peak(f, x, top, half, snow=0, kind=S_MTN, cap=S_WHEEL):
    """A single mountain to logical row `top`, `half` wide at the base; snow: rows of snowcap."""
    f.fill(triangle((x - half, SB), (x + half, SB), (x, R(top))), kind)
    if snow:
        sy = R(top) + snow
        w = half * snow / (SB - R(top))
        f.fill({(px, py) for px, py in triangle((x - half, SB), (x + half, SB), (x, R(top))) if py <= sy
                and (py < sy - 1 or (px * 7 + py) % 3)}, cap)


def block(f, x0, x1, top, kind=S_BLD, win=True, lit=True, gap=3):
    t = R(top)
    f.fill(rect(x0, t, x1, SB - 1), kind)
    if lit:
        f.fill(rect(x1, t, x1, SB - 1), S_LIT)
    if win:
        for y in range(t + 2, SB - 2, gap):
            for x in range(x0 + 1 + (x1 - x0 > 4), x1 - (x1 - x0 > 4), 2):
                f.set(x, y, S_WIN)


def filler(f, x0, x1, lo, hi, seed):
    """Low buildings of varied heights between x0 and x1 (logical tops between lo and hi)."""
    x, k = x0, seed
    while x < x1:
        k = (k * 1103515245 + 12345) & 0x7FFFFFFF
        w = 4 + k % 5
        top = lo + (k >> 8) % max(1, hi - lo)
        block(f, x, min(x1, x + w - 1), top)
        x += w + (k >> 16) % 2


def mast(f, x, top, bottom, kind=S_BLD, light=True):
    f.fill(rect(x, R(top), x, R(bottom)), kind)
    if light:
        f.set(x, R(top), S_RED)


def taper(f, cx, top, bottom, w_top, w_bot, kind=S_BLD):
    for y in range(R(top), R(bottom) + 1):
        t = (y - R(top)) / max(1, R(bottom) - R(top))
        w = w_top + (w_bot - w_top) * t
        f.fill(rect(round(cx - w), y, round(cx + w), y), kind)


def dome(f, cx, base, r, kind, ry=None):
    f.fill({(x, y) for x, y in ellipse(cx, R(base), r, ry or r) if y <= R(base)}, kind)


def tree(f, x, ly, r, kind):
    f.fill(circle(x, R(ly), r), kind)


def city_new_york():
    f = city_frame()
    filler(f, 20, 160, 92, 104, 7)
    # the Statue of Liberty on her island, on the left
    f.fill(rect(4, R(104), 16, SB - 1), S_BLD)
    f.fill(rect(8, R(96), 12, R(103)), S_LIT)
    f.fill(rect(9, R(86), 11, R(95)) | rect(8, R(90), 12, R(95)), S_TUR_B)
    f.fill(rect(9, R(84), 11, R(85)) | {(8, R(84)), (12, R(84)), (10, R(83))}, S_TUR_B)  # crown
    f.fill(rect(12, R(80), 12, R(88)), S_TUR_B)
    f.fill(rect(12, R(78), 13, R(79)), S_NEON_Y)  # the torch
    # One World Trade Center
    taper(f, 32, 46, 112, 2, 6, S_GLASS)
    f.fill(rect(32, R(46), 32, R(112)), S_LIT)
    mast(f, 32, 30, 46, S_WHEEL)
    block(f, 24, 28, 80)
    block(f, 39, 44, 84)
    block(f, 52, 58, 76)
    block(f, 60, 66, 86)
    block(f, 72, 78, 70)
    # the Empire State Building: setbacks, the lit crown, the mast
    block(f, 86, 100, 74)
    block(f, 88, 98, 60)
    block(f, 90, 96, 52)
    f.fill(rect(91, R(46), 95, R(51)), S_RIM)   # holiday colors at night
    f.fill(rect(92, R(42), 94, R(45)), S_RIM)
    mast(f, 93, 30, 41, S_WHEEL)
    block(f, 103, 108, 82)
    # the Chrysler Building: the stainless crown of arches and its needle
    block(f, 112, 120, 64)
    for k in range(4):
        f.fill(rect(113 + k, R(63 - k * 3), 119 - k, R(63 - k * 3) + 2), S_WHEEL)
        f.set(116, R(62 - k * 3), S_WIN)
    mast(f, 116, 44, 52, S_WHEEL, light=False)
    block(f, 124, 130, 78)
    # the Brooklyn Bridge: two stone towers with pointed arches, cables down to the deck
    for tx in (136, 154):
        f.fill(rect(tx - 2, R(86), tx + 2, SB - 1), S_GOLD)
        f.fill(rect(tx - 1, R(90), tx - 1, R(97)) | rect(tx + 1, R(90), tx + 1, R(97)), S_T)
    f.fill(rect(130, R(104), 159, R(105)), S_BLD)
    for x in range(130, 160):
        y = 86 + 17 * ((x - 145) / 9) ** 2 if abs(x - 145) <= 9 else 86 + (abs(x - 145) - 9) * 1.8
        f.set(x, R(min(104, round(y))), S_LIT)
    return f


def city_los_angeles():
    f = city_frame()
    ridge(f, 30, [(5, 17, 0.5), (3, 7, 1.2), (1.5, 3.1, 0)])  # the Hollywood Hills
    for i, ch in enumerate("HOLLYWOOD"):  # 3x3 letters, white, on the hillside
        x0 = 14 + i * 4
        pts = {"H": [(0, 0), (0, 1), (0, 2), (1, 1), (2, 0), (2, 1), (2, 2)], "O": [(0, 0), (1, 0), (2, 0), (0, 1), (2, 1), (0, 2), (1, 2), (2, 2)],
               "L": [(0, 0), (0, 1), (0, 2), (1, 2), (2, 2)], "Y": [(0, 0), (2, 0), (1, 1), (1, 2)],
               "W": [(0, 0), (0, 1), (0, 2), (1, 1), (2, 0), (2, 1), (2, 2)], "D": [(0, 0), (1, 0), (0, 1), (2, 1), (0, 2), (1, 2)]}[ch]
        f.fill({(x0 + a, R(87) + b + (i % 2 == 0 and i in (0, 8))) for a, b in pts}, S_WHEEL)
    # Griffith Observatory on its ridge
    f.fill(rect(50, R(93), 62, R(96)), S_WHEEL)
    dome(f, 56, 93, 3, S_GLASS)
    dome(f, 51, 93, 1.5, S_GLASS)
    dome(f, 61, 93, 1.5, S_GLASS)
    # downtown: the Wilshire Grand's sail and spire, the US Bank Tower's crown
    filler(f, 70, 160, 94, 104, 3)
    block(f, 84, 92, 66, S_GLASS)
    f.fill(triangle((84, R(66)), (92, R(66)), (92, R(56))), S_GLASS)
    mast(f, 91, 46, 56, S_WHEEL)
    block(f, 100, 108, 58)
    for k in range(3):
        f.fill(rect(101 + k, R(57 - k * 2), 107 - k, R(57 - k * 2)), S_NEON_C)
    f.fill(rect(103, R(51), 105, R(52)), S_NEON_C)
    block(f, 112, 118, 72)
    block(f, 121, 128, 66, S_GLASS)
    block(f, 132, 137, 80)
    # palm trees along the front
    for x, top in ((6, 92), (24, 96), (68, 90), (142, 92), (152, 96)):
        f.fill(rect(x, R(top), x, SB - 1), S_LIT)
        for dx, dy in ((-3, 1), (-2, 0), (-1, -1), (1, -1), (2, 0), (3, 1), (0, -1), (-2, 1), (2, 1)):
            f.set(x + dx, R(top) + dy, S_TUR_B)
    return f


def city_san_francisco():
    f = city_frame()
    ridge(f, 22, [(5, 11, 2.0), (2, 4, 0.3)], x0=0, x1=72)  # the Marin Headlands
    # the Golden Gate Bridge
    deck = R(104)
    f.fill(rect(0, deck, 76, deck + 1), S_TUR_R)
    for tx in (16, 58):
        f.fill(rect(tx - 1, R(74), tx + 1, SB - 1), S_TUR_R)
        for y in (R(78), R(86), R(94)):
            f.fill(rect(tx - 2, y, tx + 2, y), S_TUR_R)
    for x in range(0, 77):  # main cables: one sag between the towers, down to the ends outside them
        if 16 <= x <= 58:  # the main span sags from the tower tops to just above the deck
            y = 75 + 26 * (1 - ((x - 37) / 21) ** 2)
        else:
            d = 16 - x if x < 16 else x - 58
            y = 75 + d * 1.7
        y = min(103, round(y))
        f.set(x, R(y), S_TUR_R)
        if (x % 3 == 0) and y < 103:
            f.fill(rect(x, R(y) + 1, x, deck - 1), S_LIT)
    # the city: Coit Tower, the Transamerica Pyramid, Salesforce Tower, Sutro Tower on its hill
    filler(f, 78, 160, 92, 104, 11)
    f.fill(rect(82, R(88), 84, R(100)), S_WHEEL)
    f.fill(rect(81, R(88), 85, R(88)), S_WHEEL)
    taper(f, 100, 56, 112, 0, 5, S_WHEEL)
    f.fill(rect(98, R(76), 98, R(80)) | rect(102, R(76), 102, R(80)), S_WHEEL)  # its wings
    block(f, 112, 122, 54, S_GLASS)
    f.fill(ellipse(117, R(54), 5, 3) & {(x, y) for x in range(160) for y in range(R(54) + 1)}, S_GLASS)
    f.fill(rect(113, R(52), 121, R(54)), S_NEON_C)  # the light sculpture at the top
    block(f, 126, 132, 70)
    ridge(f, 14, [(2, 6, 0)], x0=138, x1=160)
    for leg in (-2, 0, 2):
        f.fill(line(150 + leg * 2, R(98), 150 + leg, R(70)), S_TUR_R)
    f.fill(rect(147, R(74), 153, R(74)) | rect(148, R(80), 152, R(80)), S_TUR_R)
    f.set(150, R(68), S_RED)
    return f


def city_chicago():
    f = city_frame()
    filler(f, 0, 160, 92, 104, 5)
    # Willis Tower: bundled black tubes stepping back, two antennas
    block(f, 20, 34, 64, S_GLASS)
    block(f, 22, 32, 54, S_GLASS)
    block(f, 24, 30, 44, S_GLASS)
    for x in (25, 29):
        mast(f, x, 26, 43, S_WHEEL)
    block(f, 38, 44, 76)
    block(f, 48, 56, 60)  # the Aon Center
    block(f, 60, 66, 82)
    # Trump Tower's setbacks and spire
    block(f, 70, 78, 70, S_GLASS)
    block(f, 72, 76, 58, S_GLASS)
    mast(f, 74, 46, 57, S_WHEEL, light=False)
    # the John Hancock Center: tapered, X-braced, two antennas
    taper(f, 94, 50, 112, 4, 8, S_GLASS)
    for y in range(R(52), SB - 2, 10):
        for k in range(10):
            w = 4 + 4 * (y + k - R(50)) / (SB - R(50))
            f.set(round(94 - w + 2 * w * k / 10), y + k, S_LIT)
            f.set(round(94 + w - 2 * w * k / 10), y + k, S_LIT)
    for x in (92, 96):
        mast(f, x, 32, 49, S_WHEEL)
    block(f, 104, 110, 74)
    # Navy Pier's wheel, lit at night
    cx, cy, r = 136, R(92), 11.5
    f.fill(line(cx, cy, cx - 5, SB - 1) | line(cx, cy, cx + 5, SB - 1), S_BLD)
    for k in range(12):
        a = k * math.pi / 6
        f.fill(line(cx, cy, cx + (r - 1) * math.cos(a), cy + (r - 1) * math.sin(a)), S_LIT)
    f.fill(circle(cx + 0.5, cy + 0.5, r) - circle(cx + 0.5, cy + 0.5, r - 1.3), S_RIM)
    # the Bean, by the path
    f.fill({(x, y) for x, y in ellipse(60, R(110), 6, 3.5) if y <= R(111)}, S_WHEEL)
    return f


def city_houston():
    f = city_frame()
    filler(f, 30, 140, 92, 104, 13)
    # a Saturn V on its pad, for Space City
    f.fill(rect(8, R(70), 10, R(106)), S_WHEEL)
    f.fill(rect(8, R(84), 10, R(85)) | rect(8, R(96), 10, R(97)), S_BLD)
    f.fill(triangle((7.5, R(70)), (10.5, R(70)), (9, R(64))), S_WHEEL)
    f.fill(rect(4, R(106), 14, SB - 1) | rect(13, R(72), 14, R(106)), S_BLD)
    # the San Jacinto Monument with its star
    taper(f, 24, 74, 108, 0.5, 2.5, S_GOLD)
    f.fill(rect(21, R(108), 27, SB - 1), S_GOLD)
    f.set(24, R(73), S_NEON_Y)
    # downtown: JPMorgan Chase Tower, Wells Fargo Plaza, the gabled Bank of America Center
    block(f, 46, 56, 54, S_GLASS)
    f.fill(rect(47, R(54), 55, R(54)), S_NEON_C)
    block(f, 60, 68, 60, S_TUR_B)
    block(f, 74, 86, 84, S_TUR_R)
    for k, (x0, top) in enumerate(((74, 76), (80, 68))):
        f.fill(rect(x0, R(top), x0 + 6, R(84)), S_TUR_R)
        f.fill(triangle((x0 - 0.5, R(top)), (x0 + 6.5, R(top)), (x0 + 3, R(top) - 5)), S_TUR_R)
    block(f, 90, 96, 64)
    block(f, 100, 106, 72)
    # Williams Tower on its own, and its beacon
    block(f, 136, 142, 58, S_GLASS)
    f.fill(rect(138, R(55), 140, R(57)), S_BLD)
    f.set(139, R(54), S_NEON_C)
    return f


def city_seattle():
    f = city_frame()
    peak(f, 42, 50, 46, snow=14)  # Mount Rainier
    ridge(f, 10, [(2, 9, 0), (1, 3, 1)])
    filler(f, 58, 160, 92, 104, 17)
    # the Space Needle
    f.fill(line(26, R(108), 29, R(66)) | line(34, R(108), 31, R(66)) | rect(29, R(66), 31, R(106)), S_WHEEL)
    f.fill(rect(28, R(84), 32, R(84)), S_WHEEL)
    f.fill({(x, y) for x, y in ellipse(30, R(63), 7, 2.5)}, S_WHEEL)
    f.fill(rect(25, R(64), 35, R(64)), S_NEON_Y)
    f.fill(rect(28, R(58), 32, R(61)), S_WHEEL)
    mast(f, 30, 50, 57, S_WHEEL)
    # downtown: Columbia Center, and friends
    block(f, 92, 100, 54, S_GLASS)
    block(f, 94, 98, 50, S_GLASS)
    block(f, 104, 110, 62)
    block(f, 114, 121, 68, S_TUR_B)
    f.fill(triangle((113.5, R(68)), (121.5, R(68)), (117.5, R(63))), S_TUR_B)
    block(f, 126, 131, 76)
    return f


def city_tokyo():
    f = city_frame()
    peak(f, 54, 64, 40, snow=9)  # Mount Fuji, far off
    filler(f, 0, 160, 90, 104, 19)
    # Tokyo Tower: red and white lattice, lit orange at night
    taper(f, 30, 50, 112, 0.5, 8, S_TUR_R)
    for y in range(R(56), SB, 6):
        f.fill({(x, y) for x in range(18, 43) if f.px[y][x] == S_TUR_R}, S_WHEEL)
    for y in range(R(60), SB, 3):
        w = 0.5 + 7.5 * (y - R(50)) / (SB - R(50))
        for x in range(round(30 - w) + 1, round(30 + w)):
            if (x + y) % 2:
                f.set(x, y, S_T)
    f.fill(rect(26, R(80), 34, R(82)) | rect(28, R(66), 32, R(67)), S_TUR_R)
    mast(f, 30, 42, 49, S_WHEEL)
    # neon blocks
    block(f, 60, 68, 80)
    f.fill(rect(61, R(82), 61, R(96)), S_NEON_P)
    block(f, 72, 80, 72, S_GLASS)
    f.fill(rect(79, R(76), 79, R(92)), S_NEON_C)
    block(f, 84, 90, 86)
    f.fill(rect(85, R(88), 89, R(89)), S_NEON_Y)
    # Tokyo Skytree: very tall, lit blue at night
    taper(f, 118, 24, 112, 1, 5, S_NEON_C)
    for y in range(R(30), SB, 2):
        w = 1 + 4 * (y - R(24)) / (SB - R(24))
        f.set(round(118 - w + (y % 4 == 0) * 2 * w), y, S_BLD)
    f.fill(rect(114, R(54), 122, R(56)) | rect(115, R(40), 121, R(41)), S_WHEEL)
    mast(f, 118, 16, 23, S_WHEEL)
    block(f, 130, 138, 76)
    f.fill(rect(131, R(78), 137, R(78)) | rect(131, R(84), 137, R(84)), S_NEON_P)
    block(f, 144, 152, 82, S_GLASS)
    return f


def city_kyoto():
    f = city_frame()
    ridge(f, 26, [(6, 14, 0.4), (2.5, 6, 1.0), (1, 2.3, 0)])  # Higashiyama
    # the five-story pagoda: tiered roofs that sweep up at the ends
    cx = 46
    for k in range(5):
        y = 62 + k * 9
        w = 7 + k * 1.4
        f.fill(rect(round(cx - w + 3), R(y + 2), round(cx + w - 3), R(y + 8)), S_GOLD)
        roof = triangle((cx - w - 1, R(y + 2)), (cx + w + 1, R(y + 2)), (cx, R(y - 2))) | rect(round(cx - w), R(y + 1), round(cx + w), R(y + 2))
        f.fill(roof, S_TUR_B)
        f.set(round(cx - w - 1), R(y), S_TUR_B)
        f.set(round(cx + w + 1), R(y), S_TUR_B)
    f.fill(rect(cx, R(48), cx, R(61)), S_GOLD)  # the finial
    for y in range(52, 61, 2):
        f.fill(rect(cx - 1, R(y), cx + 1, R(y)), S_GOLD)
    # Kyoto Tower, white with its red top
    f.fill(rect(126, R(96), 138, SB - 1), S_BLD)
    taper(f, 132, 64, 96, 1, 2, S_WHEEL)
    f.fill(rect(129, R(66), 135, R(70)), S_WHEEL)
    f.fill(rect(130, R(64), 134, R(65)), S_TUR_R)
    mast(f, 132, 58, 63, S_WHEEL)
    # a vermilion torii in front
    f.fill(rect(82, R(88), 110, R(89)) | rect(80, R(86), 112, R(87)), S_TUR_R)
    f.fill({(79, R(86)), (113, R(86)), (78, R(85)), (114, R(85))}, S_TUR_R)
    f.fill(rect(85, R(93), 107, R(94)), S_TUR_R)
    f.fill(rect(87, R(88), 89, SB - 1) | rect(103, R(88), 105, SB - 1), S_TUR_R)
    f.fill(rect(95, R(90), 97, R(93)), S_GOLD)
    # cherry trees in bloom
    for x, ly, r in ((8, 98, 7), (20, 102, 6), (66, 100, 7), (118, 102, 6), (148, 98, 8), (158, 104, 5)):
        f.fill(rect(x, R(ly), x, SB - 1), S_LIT)
        f.fill(circle(x, R(ly), r) | circle(x - r * 0.6, R(ly) + 2, r * 0.7) | circle(x + r * 0.6, R(ly) + 2, r * 0.7), S_NEON_P)
        f.fill({(px, py) for px, py in circle(x, R(ly), r) if (px * 5 + py * 3) % 11 == 0}, S_NEON_Y)
    return f


def city_agra():
    f = city_frame()
    # the gardens' cypress rows
    for x in range(2, 160, 6):
        f.fill(ellipse(x, R(106), 1.6, 5), S_TUR_B)
    # the red sandstone mosque and guest house at the sides
    for x0 in (4, 128):
        f.fill(rect(x0, R(96), x0 + 26, SB - 1), S_TUR_R)
        for k in range(3):
            dome(f, x0 + 5 + k * 8, 96, 3, S_SPHERE)
        f.fill(rect(x0 + 11, R(99), x0 + 15, R(106)), S_BLD)
    # the Taj Mahal: plinth, the four minarets, the hall with its arches, the onion dome
    f.fill(rect(40, R(100), 120, R(104)), S_SPHERE)
    for x in (44, 116):
        f.fill(rect(x - 1, R(70), x + 1, R(100)), S_SPHERE)
        for y in (78, 86, 94):
            f.fill(rect(x - 2, R(y), x + 2, R(y)), S_LIT)
        dome(f, x, 70, 2, S_SPHERE)
        f.set(x, R(66), S_GOLD)
    f.fill(rect(58, R(80), 102, R(100)), S_SPHERE)
    for x0, top, w in ((76, 82, 8), (62, 86, 4), (92, 86, 4)):
        f.fill(rect(x0, R(top), x0 + w, R(97)), S_GLASS)
        f.fill(triangle((x0, R(top)), (x0 + w, R(top)), (x0 + w / 2, R(top) - 3)), S_GLASS)
    f.fill(rect(70, R(70), 90, R(79)), S_SPHERE)  # the drum
    onion = {(x, y) for x, y in ellipse(80, R(62), 11, 10) if y <= R(70)}
    f.fill(onion | triangle((76, R(53)), (84, R(53)), (80, R(46))), S_SPHERE)
    f.fill(rect(80, R(40), 80, R(46)), S_GOLD)
    for x in (64, 96):
        f.fill({(px, py) for px, py in ellipse(x, R(76), 4, 4) if py <= R(78)} | rect(x - 4, R(78), x + 4, R(80)), S_SPHERE)
        f.set(x, R(71), S_GOLD)
    return f


def city_new_delhi():
    f = city_frame()
    filler(f, 0, 160, 98, 106, 23)
    # the Qutub Minar: a fluted tower with balconies
    taper(f, 18, 42, 112, 1.5, 4.5, S_TUR_R)
    for y in (58, 74, 90):
        f.fill(rect(13, R(y), 23, R(y)), S_GOLD)
    for y in range(R(44), SB, 2):
        f.set(18, y, S_GOLD)
    # Rashtrapati Bhavan's dome
    f.fill(rect(36, R(94), 62, SB - 1), S_TUR_R)
    f.fill(rect(42, R(88), 56, R(93)), S_GOLD)
    dome(f, 49, 88, 6, S_GOLD, 5)
    f.set(49, R(82), S_RED)
    # India Gate
    f.fill(rect(76, R(78), 100, SB - 1), S_GOLD)
    f.fill(rect(83, R(88), 93, SB - 1) | triangle((83, R(88)), (93, R(88)), (88, R(84))), S_T)
    f.fill(rect(78, R(74), 98, R(77)), S_GOLD)
    f.fill(rect(84, R(70), 92, R(73)), S_GOLD)
    dome(f, 88, 70, 2.5, S_GOLD, 2)
    f.fill(rect(75, R(80), 101, R(80)), S_LIT)
    # the Lotus Temple: white petals
    for k, (dx, h, w) in enumerate(((-12, 8, 5), (-6, 13, 5), (0, 16, 5), (6, 13, 5), (12, 8, 5))):
        x = 132 + dx
        f.fill(triangle((x - w, SB - 2), (x + w, SB - 2), (x + dx * 0.15, SB - 2 - h)), S_SPHERE)
    f.fill(rect(116, SB - 2, 148, SB - 1), S_LIT)
    return f


def city_mexico_city():
    f = city_frame()
    peak(f, 22, 58, 34, snow=10)                       # Popocatepetl
    izta = [(5, 9, 0.2), (2, 3.4, 1)]
    ridge(f, 27, izta, x0=48, x1=112)  # Iztaccihuatl, the sleeping woman, snow along her top
    for x in range(54, 106):
        y = round(SB - (27 + sum(a_ * math.sin(x / p_ + ph) for a_, p_, ph in izta)))
        f.fill(rect(x, y, x, y + 1 + (x % 3 == 0)), S_WHEEL)
    filler(f, 0, 160, 94, 106, 29)
    # Torre Latinoamericana with its mast
    block(f, 30, 38, 62, S_GLASS)
    block(f, 31, 37, 56, S_GLASS)
    mast(f, 34, 44, 55, S_WHEEL)
    # the Palacio de Bellas Artes: marble, with its orange domes
    f.fill(rect(48, R(94), 76, SB - 1), S_SPHERE)
    dome(f, 62, 94, 6, S_GOLD, 6)
    dome(f, 62, 88, 2, S_GOLD)
    f.set(62, R(85), S_NEON_Y)
    dome(f, 51, 94, 2.5, S_GOLD)
    dome(f, 73, 94, 2.5, S_GOLD)
    # Torre Reforma and friends
    block(f, 90, 98, 58, S_GLASS)
    f.fill(line(90, R(58), 98, R(66)), S_LIT)
    block(f, 102, 108, 70)
    # the Angel of Independence on her column
    f.fill(rect(124, R(104), 136, SB - 1), S_LIT)
    f.fill(rect(129, R(74), 131, R(103)), S_SPHERE)
    f.fill(rect(128, R(74), 132, R(75)), S_GOLD)
    f.fill(rect(130, R(69), 130, R(73)) | {(128, R(70)), (129, R(71)), (131, R(71)), (132, R(70)), (127, R(69)), (133, R(69))}, S_GOLD)
    f.set(130, R(68), S_NEON_Y)
    return f


def city_paris():
    f = city_frame()
    ridge(f, 12, [(3, 8, 0.0)], x0=110, x1=160)  # Montmartre
    filler(f, 0, 160, 98, 106, 31)
    # Sacre-Coeur on its hill
    f.fill(rect(126, R(90), 146, R(100)), S_SPHERE)
    dome(f, 136, 90, 5, S_SPHERE, 6)
    f.fill(rect(136, R(80), 136, R(84)), S_SPHERE)
    dome(f, 129, 90, 2.5, S_SPHERE)
    dome(f, 143, 90, 2.5, S_SPHERE)
    # the Arc de Triomphe
    f.fill(rect(10, R(90), 30, SB - 1), S_LIT)
    f.fill(rect(16, R(97), 24, SB - 1), S_T)
    dome(f, 20, 97, 4, S_T, 3)
    f.fill(rect(9, R(89), 31, R(90)), S_BLD)
    # the Eiffel Tower: it sparkles on the hour after dark
    for y in range(R(30), SB):
        t = (y - R(30)) / (SB - R(30))
        w = 0.5 + 18 * t ** 2.2
        if y > R(96):  # the great arch between the legs
            inner = (w - 4) * math.sqrt(max(0, 1 - ((SB - 1 - y) / (SB - R(96))) ** 2))
        else:
            inner = 0
        for x in range(round(76 - w), round(76 + w) + 1):
            if abs(x - 76) >= inner and (abs(x - 76) > w - 2.2 or (x + y) % 3 == 0 or t < 0.35):
                f.set(x, y, S_GOLD)
    for y, w in ((R(64), 4), (R(86), 9)):
        f.fill(rect(76 - w, y, 76 + w, y + 1), S_GOLD)
    mast(f, 76, 22, 30, S_GOLD)
    # Tour Montparnasse
    block(f, 100, 107, 76, S_GLASS)
    return f


def city_london():
    f = city_frame()
    filler(f, 0, 160, 96, 106, 37)
    # the Palace of Westminster and the Elizabeth Tower (Big Ben)
    f.fill(rect(2, R(96), 30, SB - 1), S_GOLD)
    for x in range(3, 30, 3):
        f.fill(rect(x, R(94), x, R(95)), S_GOLD)
    f.fill(rect(32, R(60), 37, SB - 1), S_GOLD)
    f.fill(rect(32, R(64), 37, R(68)), S_WHEEL)  # the clock face
    f.set(34, R(66), S_BLD)
    f.set(35, R(65), S_BLD)
    f.fill(triangle((31.5, R(60)), (37.5, R(60)), (34.5, R(52))), S_GOLD)
    f.set(34, R(51), S_GOLD)
    # the London Eye, lit at night
    cx, cy, r = 62, R(86), 14.5
    f.fill(line(cx, cy, cx + 8, SB - 1) | line(cx, cy, cx + 6, SB - 1), S_BLD)
    for k in range(16):
        a = k * math.pi / 8
        f.fill(line(cx, cy, cx + (r - 1) * math.cos(a), cy + (r - 1) * math.sin(a)), S_LIT)
    f.fill(circle(cx + 0.5, cy + 0.5, r) - circle(cx + 0.5, cy + 0.5, r - 1.3), S_RIM)
    for k in range(16):
        a = k * math.pi / 8 + 0.2
        f.set(round(cx + (r + 1) * math.cos(a)), round(cy + (r + 1) * math.sin(a)), S_WHEEL)
    # St Paul's dome
    f.fill(rect(86, R(94), 98, SB - 1), S_LIT)
    dome(f, 92, 92, 5, S_LIT, 5)
    f.fill(rect(92, R(83), 92, R(87)), S_GOLD)
    # the Gherkin and the Shard
    f.fill(ellipse(108, R(84), 3.5, 12) & {(x, y) for x in range(160) for y in range(SB)}, S_TUR_B)
    taper(f, 124, 40, 112, 0.5, 7, S_GLASS)
    f.fill({(124, y) for y in range(R(44), SB)}, S_LIT)
    # Tower Bridge
    for tx in (142, 154):
        f.fill(rect(tx - 2, R(84), tx + 2, SB - 1), S_GOLD)
        f.fill(triangle((tx - 2.5, R(84)), (tx + 2.5, R(84)), (tx, R(79))), S_TUR_B)
    f.fill(rect(144, R(87), 152, R(87)) | rect(137, R(102), 159, R(103)), S_TUR_B)
    return f


def city_dubai():
    f = city_frame()
    ridge(f, 6, [(2, 13, 0.0), (1, 5, 1)], kind=S_MTN)  # dunes
    filler(f, 0, 160, 86, 104, 41)
    # the Burj Khalifa: stepped wings, the long spire
    for k, (w, top) in enumerate(((7, 80), (5.5, 64), (4, 50), (2.5, 38), (1.5, 30))):
        f.fill(rect(round(70 - w), R(top), round(70 + w), SB - 1), S_WHEEL)
        f.set(round(70 + w), R(top), S_LIT)
    f.fill(rect(70, R(16), 70, R(30)), S_WHEEL)
    for y in range(R(32), SB, 4):
        f.set(69, y, S_WIN)
        f.set(71, y + 2, S_WIN)
    # the Emirates Towers
    for x, top in ((96, 58), (104, 64)):
        f.fill(rect(x - 2, R(top), x + 2, SB - 1), S_GLASS)
        f.fill(triangle((x - 2.5, R(top)), (x + 2.5, R(top)), (x + 2, R(top) - 6)), S_GLASS)
    # the Burj Al Arab's sail, on the right
    f.fill(rect(140, R(66), 141, SB - 1), S_WHEEL)
    for y in range(R(66), SB - 2):
        t = (y - R(66)) / (SB - 2 - R(66))
        w = 10 * math.sin(t * math.pi * 0.95)
        f.fill(rect(141, y, 141 + round(w), y), S_WHEEL)
    f.fill(rect(150, R(74), 154, R(75)), S_LIT)  # the helipad
    return f


def palm(f, x, top, lean=1, trunk=S_GOLD, leaf=S_TUR_B):
    """A palm with its crown at logical row `top`, leaning `lean` pixels over its height."""
    h = SB - R(top)
    for k in range(h):
        f.set(round(x - lean * (1 - k / h) ** 2 * 4), SB - 1 - k, trunk)
    cx, cy = round(x - lean * 0), R(top)
    for dx, dy in ((-7, 2), (-5, -2), (-2, -4), (2, -4), (5, -2), (7, 2), (-4, 4), (4, 4)):
        n = max(abs(dx), abs(dy))
        for k in range(n + 1):
            f.set(cx + round(dx * k / n), cy + round(dy * k / n + (k / n) ** 2 * 2), leaf)
    f.fill({(cx, cy), (cx - 1, cy + 1), (cx + 1, cy + 1)}, trunk)


def pine(f, x, top, half, snow=False, kind=S_TUR_B):
    """A fir: three tiers down from logical row `top`."""
    t, h = R(top), SB - R(top)
    f.fill(rect(x, SB - 3, x, SB - 1), S_GOLD)
    for k in range(3):
        y0 = t + k * h // 4
        tier = triangle((x - half * (k + 2) / 4, y0 + h // 2.4), (x + half * (k + 2) / 4, y0 + h // 2.4), (x, y0))
        f.fill(tier, kind)
        if snow:
            f.fill({(px, py) for px, py in tier if py <= y0 + 2 + k and (px + py) % 3}, S_WHEEL)


def city_sydney():
    f = city_frame()
    filler(f, 60, 100, 84, 100, 11)  # the city behind the harbour
    block(f, 70, 75, 70)
    block(f, 80, 86, 76)
    f.fill(rect(92, R(60), 92, R(84)), S_BLD)  # Sydney Tower: a gold pod on a thin stem
    f.fill(rect(89, R(60), 95, R(64)), S_GOLD)
    f.fill(rect(90, R(58), 94, R(59)), S_GOLD)
    mast(f, 92, 50, 57)
    # the Harbour Bridge: the arch, its deck, the hangers and the stone pylons
    for x in range(100, 157):
        t = (x - 128) / 28
        top = 70 + 24 * t * t
        f.fill(rect(x, R(round(top)), x, R(round(top)) + 1), S_RIM)
        low = 80 + 14 * t * t
        f.set(x, R(round(low)), S_RIM)
        if x % 4 == 0:
            f.fill(rect(x, R(round(top)), x, R(94)), S_RIM)
    f.fill(rect(96, R(94), 159, R(95)), S_RIM)
    for x0 in (96, 154):
        f.fill(rect(x0, R(84), x0 + 5, SB - 1), S_SPHERE)
        f.fill(rect(x0 + 1, R(82), x0 + 4, R(83)), S_SPHERE)
    # the Opera House: shells on a platform, tallest in the middle
    f.fill(rect(6, R(104), 62, SB - 1), S_GOLD)
    for x0, w, top in ((8, 12, 92), (16, 16, 84), (28, 20, 76), (44, 14, 88), (52, 10, 95)):
        shell = {(x, y) for x, y in ellipse(x0 + w, R(104), w, R(104) - R(top)) if x <= x0 + w and y <= R(104)}
        f.fill(shell, S_SPHERE)
        f.fill({(x, y) for x, y in shell if (x + 1, y) not in shell or (x - 1, y) not in shell or (x, y - 1) not in shell}, S_GLASS)
    return f


def city_rome():
    f = city_frame()
    ridge(f, 16, [(4, 18, 0.6), (2, 7, 1.4)])  # the hills
    # the Colosseum: four tiers of arches, the outer wall higher on the left
    for x in range(14, 97):
        t = (x - 55) / 41
        top = 74 + 5 * t * t + (0 if x < 60 else 9)
        f.fill(rect(x, R(round(top)), x, SB - 1), S_SPHERE)
    for tier, y in enumerate((80, 89, 98, 106)):
        for x in range(17, 95, 6):
            if tier == 0 and x >= 60:
                continue
            f.fill(rect(x, R(y), x + 2, R(y + 5)), S_GLASS)
            f.set(x + 1, R(y) - 1, S_GLASS)
    # St. Peter's: the dome on its drum, the lantern, the front below
    f.fill(rect(112, R(98), 152, SB - 1), S_GOLD)
    for x in range(115, 151, 5):
        f.fill(rect(x, R(101), x + 1, R(110)), S_LIT)
    f.fill(rect(122, R(86), 142, R(98)), S_GOLD)
    dome(f, 132, 86, 11, S_TUR_B, 13)
    f.fill(rect(130, R(68), 134, R(73)), S_GOLD)
    f.fill(rect(132, R(63), 132, R(67)), S_GOLD)
    f.fill(rect(131, R(65), 133, R(65)), S_GOLD)
    # umbrella pines
    for x, ly in ((4, 92), (104, 90), (156, 94)):
        f.fill(rect(x, R(ly), x, SB - 1), S_BLD)
        f.fill({(px, py) for px, py in ellipse(x, R(ly), 7, 4) if py <= R(ly) + 1}, S_NEON_C)
    return f


def city_cairo():
    f = city_frame()
    ridge(f, 8, [(3, 22, 0.3), (1.5, 9, 2.0)])  # the dunes
    # the three pyramids of Giza, the far side of each in shade
    for x, top, half in ((104, 52, 44), (56, 64, 34), (22, 84, 20)):
        tri = triangle((x - half, SB), (x + half, SB), (x, R(top)))
        f.fill(tri, S_GOLD)
        f.fill({(px, py) for px, py in tri if px > x + (py - R(top)) * 0.18}, S_TUR_R)
    f.fill({(104, R(52)), (103, R(53)), (104, R(53)), (105, R(53))}, S_SPHERE)  # what's left of its casing
    # the Sphinx, looking east
    f.fill(rect(128, R(104), 152, SB - 1), S_TUR_R)
    f.fill(rect(148, R(96), 154, R(104)), S_GOLD)
    f.fill(rect(147, R(98), 147, R(104)) | rect(155, R(98), 155, R(103)), S_TUR_R)
    # date palms
    for x, top, lean in ((6, 92, 1), (72, 96, -1), (124, 94, 1)):
        palm(f, x, top, lean, S_BLD, S_TUR_B)
    return f


def city_rio():
    f = city_frame()
    ridge(f, 22, [(8, 20, 2.2), (3, 8, 0.5)])  # the hills around the bay
    # Corcovado, with Christ the Redeemer on top
    f.fill({(x, y) for x, y in ellipse(38, SB, 30, R(113) - R(58)) if y < SB}, S_MTN)
    f.fill(rect(38, R(46), 38, R(57)), S_SPHERE)
    f.fill(rect(32, R(49), 44, R(49)), S_SPHERE)
    f.fill(rect(37, R(44), 39, R(45)), S_SPHERE)
    f.fill(rect(36, R(57), 40, R(58)), S_LIT)
    # Sugarloaf and the hill beside it, the cable between them
    f.fill({(x, y) for x, y in ellipse(128, SB, 16, R(113) - R(60)) if y < SB}, S_TUR_R)
    f.fill({(x, y) for x, y in ellipse(98, SB, 14, R(113) - R(88)) if y < SB}, S_TUR_R)
    for x in range(100, 124):
        f.set(x, R(round(87 - (x - 100) * 1.05 + ((x - 112) / 12) ** 2 * 3 - 3)), S_RIM)
    f.fill(rect(110, R(78), 112, R(79)), S_NEON_Y)
    # the beachfront
    filler(f, 60, 92, 96, 106, 5)
    filler(f, 142, 160, 98, 106, 9)
    for x, top, lean in ((4, 96, 1), (150, 94, -1)):
        palm(f, x, top, lean, S_BLD, S_TUR_B)
    return f


def scene_beach():
    f = city_frame()
    # the sea to the horizon, with a few whitecaps, and the sand in front
    f.fill(rect(0, R(92), 159, SB - 1), S_NEON_C)
    for x, y in ((12, 95), (40, 98), (66, 94), (96, 97), (120, 95), (146, 99), (28, 101), (84, 102), (134, 103)):
        f.fill(rect(x, R(y), x + 4, R(y)), S_WHEEL)
    for x in range(160):
        h = 6 + 2.5 * math.sin(x / 17 + 1) + 1.2 * math.sin(x / 5)
        f.fill(rect(x, round(SB - h), x, SB - 1), S_GOLD)
    # a lighthouse on its rock
    f.fill({(x, y) for x, y in ellipse(134, SB, 20, 12) if y < SB}, S_MTN)
    taper(f, 134, 62, 102, 3, 5, S_SPHERE)
    for y in (70, 82, 94):
        taper(f, 134, y, y + 5, 3 + (y - 62) / 20, 3.3 + (y - 62) / 20, S_TUR_R)
    f.fill(rect(130, R(58), 138, R(61)), S_BLD)
    f.fill(rect(132, R(54), 136, R(57)), S_NEON_Y)
    f.fill(triangle((130, R(53)), (138, R(53)), (134, R(49))), S_TUR_R)
    # a sailboat
    f.fill(rect(60, R(90), 74, R(91)), S_TUR_R)
    f.fill(triangle((67, R(72)), (67, R(88)), (76, R(88))), S_SPHERE)
    f.fill(triangle((66, R(76)), (66, R(88)), (60, R(88))), S_SPHERE)
    # a parasol and a towel
    f.fill(rect(34, R(100), 34, R(110)), S_BLD)
    f.fill({(x, y) for x, y in ellipse(34, R(100), 9, 5) if y <= R(100)}, S_TUR_R)
    f.fill({(x, y) for x, y in ellipse(34, R(100), 9, 5) if y <= R(100) and (x // 3) % 2}, S_SPHERE)
    f.fill(rect(40, R(109), 52, R(110)), S_NEON_P)
    for x, top, lean in ((8, 70, 1), (20, 82, -1), (100, 86, 1)):
        palm(f, x, top, lean, S_BLD, S_TUR_B)
    return f


def scene_cabin():
    f = city_frame()
    peak(f, 40, 40, 46, snow=14)
    peak(f, 112, 30, 54, snow=18)
    peak(f, 150, 56, 30, snow=10)
    ridge(f, 14, [(4, 16, 0.8), (2, 6, 2.0)], kind=S_TUR_B)  # the forest along the foot of them
    for x, top, half in ((6, 78, 7), (20, 86, 6), (34, 80, 7), (118, 84, 7), (132, 76, 8), (148, 86, 6), (158, 80, 7)):
        pine(f, x, top, half, snow=True)
    # the log cabin: lit windows, snow on the roof, smoke from the chimney
    f.fill(rect(58, R(92), 98, SB - 1), S_GOLD)
    for y in range(94, 112, 3):
        f.fill(rect(58, R(y), 98, R(y)), S_TUR_R)
    f.fill(triangle((54, R(92)), (102, R(92)), (78, R(76))), S_SPHERE)
    f.fill(rect(54, R(91), 102, R(92)), S_SPHERE)
    f.fill(rect(90, R(72), 94, R(84)), S_TUR_R)
    f.fill(rect(89, R(71), 95, R(71)), S_SPHERE)
    for i, (x, y) in enumerate(((93, 67), (95, 63), (94, 59), (96, 55))):
        f.fill(circle(x, R(y), 1 + i * 0.4), S_GLASS)
    for x0 in (62, 86):
        f.fill(rect(x0, R(97), x0 + 7, R(104)), S_WIN)
        f.fill(rect(x0 + 3, R(97), x0 + 4, R(104)) | rect(x0, R(100), x0 + 7, R(100)), S_TUR_R)
    f.fill(rect(74, R(98), 81, SB - 1), S_TUR_R)
    f.set(80, R(105), S_NEON_Y)
    f.fill(rect(72, R(88), 84, R(90)), S_NEON_Y)  # a string of lights under the eaves
    # drifts in front
    for x in range(160):
        h = 3 + 1.5 * math.sin(x / 11) + math.sin(x / 4 + 2)
        f.fill(rect(x, round(SB - h), x, SB - 1), S_WHEEL)
    return f


CITIES = {  # key: name, lat, lon, drawing, class colors, flags, beam
    "new_york": {"name": "New York", "lat": 40.71, "lon": -74.01, "draw": city_new_york,
                 "colors": {S_TUR_B: ((110, 180, 160), 0.7, 0.35), S_GOLD: ((170, 140, 110), 0.5, 0.15)}},
    "los_angeles": {"name": "Los Angeles", "lat": 34.05, "lon": -118.24, "draw": city_los_angeles,
                    "colors": {S_TUR_B: ((70, 150, 80), 0.7, 0.25), S_MTN: ((150, 130, 100), 0.45, 0.2)}},
    "san_francisco": {"name": "San Francisco", "lat": 37.77, "lon": -122.42, "draw": city_san_francisco,
                      "colors": {S_TUR_R: ((220, 80, 40), 0.85, 0.55), S_MTN: ((110, 130, 90), 0.4, 0.15)}},
    "chicago": {"name": "Chicago", "lat": 41.88, "lon": -87.63, "draw": city_chicago, "colors": {}},
    "houston": {"name": "Houston", "lat": 29.76, "lon": -95.37, "draw": city_houston,
                "colors": {S_TUR_B: ((90, 160, 150), 0.55, 0.3), S_TUR_R: ((180, 90, 80), 0.6, 0.25), S_GOLD: ((220, 200, 160), 0.6, 0.3)}},
    "seattle": {"name": "Seattle", "lat": 47.61, "lon": -122.33, "draw": city_seattle,
                "colors": {S_MTN: ((120, 140, 170), 0.45, 0.2), S_TUR_B: ((90, 110, 140), 0.5, 0.2)}},
    "tokyo": {"name": "Tokyo", "lat": 35.68, "lon": 139.69, "draw": city_tokyo,
              "colors": {S_TUR_R: ((240, 90, 40), 0.85, 0.85), S_NEON_C: ((120, 170, 255), 0.4, 0.8), S_MTN: ((120, 140, 190), 0.4, 0.15)}},
    "kyoto": {"name": "Kyoto", "lat": 35.01, "lon": 135.77, "draw": city_kyoto, "flags": CF_PETALS,
              "colors": {S_NEON_P: ((255, 180, 205), 0.85, 0.5), S_NEON_Y: ((255, 230, 236), 0.85, 0.5), S_TUR_R: ((230, 70, 40), 0.85, 0.45),
                         S_TUR_B: ((60, 60, 70), 0.6, 0.2), S_GOLD: ((150, 90, 60), 0.6, 0.25), S_MTN: ((90, 130, 90), 0.45, 0.15)}},
    "agra": {"name": "Agra", "lat": 27.18, "lon": 78.04, "draw": city_agra,
             "colors": {S_SPHERE: ((250, 246, 238), 0.9, 0.5), S_TUR_R: ((190, 90, 60), 0.75, 0.3), S_TUR_B: ((50, 110, 60), 0.6, 0.2),
                        S_GOLD: ((230, 190, 90), 0.8, 0.5)}},
    "new_delhi": {"name": "New Delhi", "lat": 28.61, "lon": 77.21, "draw": city_new_delhi,
                  "colors": {S_SPHERE: ((250, 248, 244), 0.9, 0.55), S_TUR_R: ((190, 100, 70), 0.75, 0.3), S_GOLD: ((222, 190, 140), 0.75, 0.4)}},
    "mexico_city": {"name": "Mexico City", "lat": 19.43, "lon": -99.13, "draw": city_mexico_city,
                    "colors": {S_SPHERE: ((240, 236, 226), 0.85, 0.45), S_GOLD: ((240, 170, 60), 0.85, 0.6), S_MTN: ((120, 120, 150), 0.4, 0.15)}},
    "paris": {"name": "Paris", "lat": 48.86, "lon": 2.35, "draw": city_paris, "flags": CF_SPARKLE,
              "colors": {S_GOLD: ((150, 110, 80), 0.75, 0.75), S_SPHERE: ((248, 246, 240), 0.85, 0.45), S_MTN: ((140, 140, 120), 0.35, 0.15)}},
    "london": {"name": "London", "lat": 51.51, "lon": -0.13, "draw": city_london,
               "colors": {S_GOLD: ((200, 170, 110), 0.7, 0.45), S_TUR_B: ((70, 130, 170), 0.6, 0.3)}},
    "dubai": {"name": "Dubai", "lat": 25.20, "lon": 55.27, "draw": city_dubai,
              "colors": {S_MTN: ((222, 190, 140), 0.55, 0.2), S_WHEEL: ((235, 238, 245), 0.6, 0.55)}},
    "sydney": {"name": "Sydney", "lat": -33.87, "lon": 151.21, "draw": city_sydney,
               "colors": {S_SPHERE: ((250, 248, 240), 0.9, 0.5), S_GOLD: ((190, 150, 120), 0.7, 0.3), S_RIM: ((90, 96, 110), 0.7, 0.3),
                          S_GLASS: ((170, 176, 190), 0.85, 0.3)}},
    "rome": {"name": "Rome", "lat": 41.90, "lon": 12.50, "draw": city_rome,
             "colors": {S_SPHERE: ((226, 200, 160), 0.85, 0.4), S_GOLD: ((236, 222, 196), 0.85, 0.45), S_TUR_B: ((120, 160, 170), 0.8, 0.35),
                        S_NEON_C: ((60, 110, 70), 0.75, 0.2), S_GLASS: ((110, 84, 70), 0.8, 0.25), S_MTN: ((130, 140, 110), 0.4, 0.15)}},
    "cairo": {"name": "Cairo", "lat": 30.04, "lon": 31.24, "draw": city_cairo,
              "colors": {S_GOLD: ((230, 196, 130), 0.9, 0.35), S_TUR_R: ((186, 148, 96), 0.9, 0.25), S_MTN: ((222, 190, 140), 0.6, 0.2),
                         S_TUR_B: ((70, 130, 70), 0.75, 0.2), S_SPHERE: ((250, 244, 226), 0.9, 0.5)}},
    "rio": {"name": "Rio de Janeiro", "lat": -22.91, "lon": -43.17, "draw": city_rio,
            "colors": {S_MTN: ((70, 130, 90), 0.6, 0.2), S_TUR_R: ((120, 110, 100), 0.75, 0.25), S_SPHERE: ((250, 250, 244), 0.9, 0.8),
                       S_TUR_B: ((60, 150, 80), 0.75, 0.2)}},
    # Places that aren't cities: at the poles, so no real place's weather picks them by being near.
    "beach": {"name": "The beach", "lat": -90.0, "lon": 0.0, "draw": scene_beach,
              "colors": {S_NEON_C: ((60, 160, 210), 0.9, 0.3), S_WHEEL: ((240, 250, 255), 0.9, 0.45), S_GOLD: ((240, 216, 160), 0.9, 0.3),
                         S_SPHERE: ((250, 250, 246), 0.9, 0.5), S_TUR_R: ((226, 70, 70), 0.9, 0.4), S_TUR_B: ((50, 150, 80), 0.8, 0.2),
                         S_MTN: ((120, 112, 110), 0.7, 0.2), S_NEON_P: ((255, 150, 190), 0.9, 0.3), S_NEON_Y: ((255, 236, 150), 0.6, 1.0)}},
    "cabin": {"name": "A cabin in the snow", "lat": 90.0, "lon": 0.0, "draw": scene_cabin,
              "colors": {S_MTN: ((130, 144, 176), 0.6, 0.2), S_WHEEL: ((246, 250, 255), 0.9, 0.5), S_TUR_B: ((40, 96, 70), 0.8, 0.2),
                         S_GOLD: ((150, 100, 64), 0.85, 0.3), S_TUR_R: ((110, 70, 48), 0.85, 0.25), S_SPHERE: ((250, 252, 255), 0.9, 0.5),
                         S_GLASS: ((200, 204, 214), 0.5, 0.25)}},
}


def city_record(key):
    """(header fields, 7760-byte class image) for one city."""
    c = CITIES[key]
    f = c["draw"]()
    data = bytes((f.px[y][x] << 4) | f.px[y][x + 1] for y in range(SKY_ROWS) for x in range(0, SKY_W, 2))
    return c, data


ACTS = ["idle", "walk", "happy", "petted", "wave", "sleep", "wake", "eat", "carry", "read",
        "love", "shiver", "sad", "party", "win", "look", "drink", "dine", "game"]  # same order as enum Act in src/skins.h


# ---------- rooms: a high-rise living room, a bedroom, a dining room and a game room, with windows onto the city ----------

ROOM_W, ROOM_H, FLOOR_Y = 160, 120, 113
R_NAMES = ["T", "WALL", "WALL2", "TRIM", "FRAME", "CURT", "CURT2", "FLOOR", "FLOOR2", "RUG", "RUG2", "WOOD", "WOOD2",
           "LAMP", "PLANT", "ACCENT"]
(R_T, R_WALL, R_WALL2, R_TRIM, R_FRAME, R_CURT, R_CURT2, R_FLOOR, R_FLOOR2, R_RUG, R_RUG2, R_WOOD, R_WOOD2, R_LAMP,
 R_PLANT, R_ACCENT) = range(16)

# Day and night colors for each class (T shows the outdoor view). Lamps glow at night.
ROOM_PALS = {
    "living": (
        [(0, 0, 0), (236, 222, 200), (224, 206, 182), (250, 246, 238), (64, 56, 74), (214, 96, 124), (176, 66, 98),
         (178, 124, 82), (148, 100, 64), (84, 150, 170), (240, 222, 164), (112, 76, 52), (84, 56, 40), (255, 238, 196),
         (84, 164, 92), (212, 122, 72)],
        [(0, 0, 0), (74, 58, 86), (64, 50, 78), (104, 90, 116), (30, 24, 40), (104, 44, 72), (80, 32, 58),
         (88, 60, 52), (70, 46, 42), (44, 72, 92), (114, 98, 84), (58, 40, 36), (44, 30, 28), (255, 216, 124),
         (36, 82, 58), (104, 58, 46)]),
    "bedroom": (
        [(0, 0, 0), (198, 206, 238), (238, 242, 255), (250, 250, 255), (238, 238, 248), (156, 126, 206), (124, 98, 174),
         (192, 152, 112), (166, 128, 92), (255, 172, 192), (255, 232, 238), (232, 226, 238), (196, 190, 208),
         (255, 242, 204), (120, 192, 124), (255, 204, 124)],
        [(0, 0, 0), (42, 44, 84), (200, 240, 170), (92, 92, 132), (72, 72, 112), (62, 48, 104), (48, 38, 86),
         (72, 58, 62), (58, 46, 54), (112, 66, 92), (142, 102, 122), (82, 80, 102), (64, 62, 84), (255, 222, 142),
         (40, 82, 62), (122, 92, 82)]),
    "dining": (
        [(0, 0, 0), (196, 210, 180), (240, 234, 216), (250, 248, 240), (70, 60, 56), (170, 52, 64), (136, 36, 52),
         (170, 116, 76), (140, 92, 60), (70, 96, 150), (246, 244, 236), (120, 78, 50), (88, 56, 38), (255, 236, 180),
         (90, 160, 90), (120, 160, 210)],
        [(0, 0, 0), (58, 66, 70), (86, 84, 92), (104, 100, 112), (30, 26, 32), (88, 30, 46), (66, 22, 38),
         (84, 58, 50), (66, 44, 40), (36, 46, 76), (122, 118, 128), (60, 40, 36), (44, 30, 28), (255, 214, 120),
         (36, 80, 56), (60, 78, 110)]),
    "kitchen": (
        [(0, 0, 0), (150, 190, 180), (130, 172, 164), (252, 250, 244), (86, 80, 96), (232, 110, 90), (196, 80, 70),
         (206, 164, 120), (176, 136, 98), (110, 176, 160), (252, 226, 150), (250, 236, 200), (226, 206, 166),
         (255, 240, 200), (96, 170, 96), (240, 150, 80)],
        [(0, 0, 0), (50, 74, 84), (42, 64, 76), (112, 106, 124), (34, 30, 44), (110, 50, 58), (86, 38, 48),
         (88, 68, 62), (72, 54, 52), (48, 82, 86), (118, 104, 86), (104, 96, 104), (84, 78, 88), (255, 218, 130),
         (38, 82, 58), (112, 70, 50)]),
    "game": (
        [(0, 0, 0), (92, 96, 150), (110, 116, 176), (200, 204, 236), (34, 34, 46), (240, 110, 150), (255, 210, 90),
         (110, 104, 130), (96, 90, 116), (220, 70, 80), (70, 180, 170), (56, 52, 80), (40, 38, 60), (120, 240, 255),
         (90, 170, 100), (255, 90, 200)],
        [(0, 0, 0), (30, 30, 62), (40, 40, 80), (70, 70, 110), (14, 14, 22), (120, 50, 90), (130, 100, 50),
         (46, 42, 62), (40, 36, 54), (110, 34, 50), (30, 90, 96), (24, 22, 38), (18, 16, 30), (110, 240, 255),
         (36, 80, 60), (255, 80, 200)]),
}


def room_base(f, wall2):
    for y in range(ROOM_H):
        for x in range(ROOM_W):
            if y < 2 or y in (111, 112):
                c = R_TRIM
            elif y >= FLOOR_Y:
                seam = y == 116 or (y < 116 and (x + 7) % 23 == 0) or (y > 116 and (x + 15) % 29 == 0)
                c = R_FLOOR2 if seam else R_FLOOR
            else:
                c = R_WALL2 if wall2(x, y) else R_WALL
            f.set(x, y, c)


def room_window(f, x0, y0, x1, y1):
    """Outer frame, inclusive, 2 pixels thick, with a sill under it. Returns the glass."""
    f.fill(rect(x0, y0, x1, y1), R_FRAME)
    f.fill(rect(x0 + 2, y0 + 2, x1 - 2, y1 - 2), R_T)
    f.fill(rect(x0 - 2, y1 + 1, x1 + 2, y1 + 2), R_TRIM)
    return x0 + 2, y0 + 2, x1 - 2, y1 - 2


def curtain(f, x_wall, y0, y1, w, tie, outward):
    """A curtain hanging from y0 to y1, w wide at the top, gathered at row `tie`."""
    for y in range(y0, y1 + 1):
        d = abs(y - tie)
        ww = max(4, round(w - 4 * max(0.0, 1 - d / 26)))
        for k in range(ww):
            x = x_wall + k if outward > 0 else x_wall - k
            f.set(x, y, R_CURT2 if k % 3 == 1 else R_CURT)
    f.fill(rect(min(x_wall, x_wall + 5 * outward), tie, max(x_wall, x_wall + 5 * outward), tie + 1), R_TRIM)


def room_living():
    f = Frame(ROOM_W, ROOM_H)
    room_base(f, lambda x, y: x % 12 == 0)
    glass = room_window(f, 10, 15, 155, 108)
    f.fill(rect(1, 13, 158, 13), R_WOOD)
    f.fill(rect(0, 12, 1, 14) | rect(158, 12, 159, 14), R_WOOD2)
    curtain(f, 1, 14, 104, 9, 66, 1)
    curtain(f, 158, 14, 104, 7, 66, -1)
    # floor lamp on the left
    f.fill(rect(7, 80, 7, 110), R_WOOD2)
    f.fill(rect(4, 110, 10, 110), R_WOOD)
    for y in range(70, 80):
        half = 2 + (y - 70) * 0.45
        f.fill(rect(round(7 - half), y, round(7 + half), y), R_LAMP)
    # a snake plant on the right
    f.fill({(x, y) for x, y in rect(146, 101, 157, 110) if abs(x - 151.5) <= 5 - (y - 101) * 0.2}, R_ACCENT)
    f.fill(rect(145, 100, 158, 100), R_WOOD2)
    for x, h in ((147, 9), (149, 14), (151, 11), (153, 16), (155, 10), (157, 7)):
        for y in range(99 - h, 100):
            f.set(x, y, R_PLANT)
            if y > 99 - h + 1:
                f.set(x + 1, y, R_PLANT)
    # a rug
    for y in range(114, 120):
        for x in range(40, 121):
            edge = y in (114, 119) or x in (40, 120)
            f.set(x, y, R_RUG2 if edge or (x + y) % 6 == 0 or (x - y) % 6 == 0 else R_RUG)
    return f, glass, (7, 75)


def room_bedroom():
    f = Frame(ROOM_W, ROOM_H)
    stars = set()
    for k in range(26):  # glow-in-the-dark stars on the wall
        h = (k * 2654435761) & 0xFFFFFFFF
        x, y = 4 + h % 150, 4 + (h >> 8) % 70
        stars |= {(x, y), (x - 1, y), (x + 1, y), (x, y - 1), (x, y + 1)} if k % 3 == 0 else {(x, y)}
    room_base(f, lambda x, y: (x, y) in stars)
    glass = room_window(f, 80, 22, 150, 92)
    f.fill(rect(70, 19, 159, 19), R_WOOD2)
    curtain(f, 71, 20, 98, 9, 60, 1)
    curtain(f, 158, 20, 98, 9, 60, -1)
    for x in range(74, 158, 6):  # fairy lights along the curtain rod
        f.set(x, 21 + (x // 6) % 2, R_LAMP)
    # her bed: a rounded headboard, a plaid blanket and a pillow
    head = rect(2, 80, 52, 112) | circle(9, 82, 7) | circle(45, 82, 7) | rect(9, 75, 45, 80)
    f.fill(head, R_WOOD)
    f.fill(rect(6, 84, 48, 91) - rect(7, 85, 47, 90), R_WOOD2)
    f.fill(rect(4, 87, 22, 93), R_TRIM)
    for y in range(93, 111):
        for x in range(2, 64):
            f.set(x, y, R_CURT2 if x % 6 == 0 or y % 5 == 0 else R_CURT)
    f.fill(rect(2, 93, 63, 93), R_TRIM)
    f.fill(rect(61, 111, 63, 112), R_WOOD2)
    # a nightstand and a lamp
    f.fill(rect(66, 99, 77, 112), R_WOOD)
    f.fill(rect(66, 104, 77, 104), R_WOOD2)
    f.set(71, 102, R_WOOD2)
    f.fill(rect(71, 94, 72, 98), R_WOOD2)
    for y in range(87, 94):
        half = 2.5 + (y - 87) * 0.4
        f.fill(rect(round(71.5 - half), y, round(71.5 + half), y), R_LAMP)
    # a round rug
    f.fill({(x, y) for x, y in ellipse(110, 117, 30, 4) if y >= FLOOR_Y}, R_RUG)
    f.fill({(x, y) for x, y in ellipse(110, 117, 30, 4) - ellipse(110, 117, 27, 2.6) if y >= FLOOR_Y}, R_RUG2)
    return f, glass, (71, 90)


def room_dining():
    f = Frame(ROOM_W, ROOM_H)
    room_base(f, lambda x, y: y >= 78)  # wainscoting below the chair rail
    f.fill(rect(0, 76, 159, 77), R_TRIM)
    for x0 in range(4, 156, 26):  # its panels
        f.fill(rect(x0, 82, x0 + 21, 106) - rect(x0 + 1, 83, x0 + 20, 105), R_TRIM)
    glass = room_window(f, 8, 14, 64, 100)
    f.fill(rect(1, 11, 71, 11), R_WOOD2)
    curtain(f, 2, 12, 104, 7, 62, 1)
    curtain(f, 70, 12, 104, 7, 62, -1)
    # the chandelier
    f.fill(rect(100, 2, 100, 29), R_WOOD2)
    f.fill(rect(97, 30, 103, 31) | rect(89, 37, 111, 38), R_WOOD2)
    for x in (90, 95, 100, 105, 110):
        f.fill(rect(x, 34, x, 36), R_TRIM)
        f.fill(rect(x, 32, x, 33), R_LAMP)
    f.fill(ellipse(100, 40, 3, 2), R_LAMP)
    # the table under a white cloth, a vase of roses and two candles on it
    f.fill(rect(80, 97, 81, 112) | rect(119, 97, 120, 112), R_WOOD2)
    f.fill(rect(76, 90, 124, 91), R_RUG2)
    f.fill(rect(76, 92, 79, 97) | rect(121, 92, 124, 97), R_RUG2)
    f.fill(rect(80, 92, 120, 92), R_TRIM)
    f.fill(rect(98, 84, 102, 89) | rect(99, 82, 101, 83), R_ACCENT)
    for x, y in ((97, 79), (100, 77), (103, 79), (99, 80), (101, 80)):
        f.fill(circle(x, y, 1.3), R_CURT)
    f.fill({(96, 81), (104, 81), (100, 81)}, R_PLANT)
    for cx in (88, 112):
        f.fill(rect(cx - 1, 88, cx + 1, 89), R_WOOD2)
        f.fill(rect(cx, 83, cx, 87), R_TRIM)
        f.fill(rect(cx, 81, cx, 82), R_LAMP)
    # chairs at the ends
    for x0, x1, seat in ((66, 70, (66, 76)), (130, 134, (124, 134))):
        f.fill(rect(x0, 80, x1, 112) - rect(x0 + 1, 82, x1 - 1, 94), R_WOOD)
        f.fill(rect(x0 + 2, 82, x0 + 2, 94), R_WOOD2)
        f.fill(rect(seat[0], 98, seat[1], 99), R_WOOD2)
        f.fill(rect(seat[0], 100, seat[0], 112) | rect(seat[1], 100, seat[1], 112), R_WOOD)
    # a china cabinet: plates behind glass, doors below
    f.fill(rect(140, 48, 158, 112), R_WOOD)
    f.fill(rect(139, 46, 159, 47), R_WOOD2)
    f.fill(rect(142, 51, 156, 83), R_WALL2)
    f.fill(rect(142, 66, 156, 66) | rect(142, 83, 156, 84), R_WOOD2)
    for x in (146, 152):
        for y in (59, 75):
            f.fill(circle(x, y, 3.3), R_ACCENT)
            f.set(x, y, R_TRIM)
    f.fill(rect(142, 88, 156, 110) - rect(143, 89, 148, 109) - rect(150, 89, 155, 109), R_WOOD2)
    f.fill({(147, 99), (151, 99)}, R_LAMP)
    # a rug under the table
    for y in range(114, 120):
        for x in range(56, 145):
            f.set(x, y, R_RUG2 if y in (114, 119) or x in (56, 144) else R_RUG)
    return f, glass, (100, 36)


def room_game():
    f = Frame(ROOM_W, ROOM_H)
    room_base(f, lambda x, y: y >= 88 or (y < 86 and x % 20 == 10))
    f.fill(rect(0, 86, 159, 87), R_TRIM)
    f.fill(rect(0, 3, 159, 3), R_LAMP)  # a light strip along the ceiling
    glass = room_window(f, 116, 14, 154, 62)
    for y in range(18, 60, 5):  # half-open blinds
        f.fill(rect(118, y, 152, y), R_TRIM)
    # an arcade cabinet, low enough to stay under the clock
    f.fill(rect(4, 69, 24, 112), R_WOOD)
    f.fill(rect(4, 64, 24, 68), R_LAMP)
    f.fill(rect(7, 66, 21, 66), R_ACCENT)
    f.fill(rect(6, 71, 22, 84), R_FRAME)
    f.fill(rect(8, 73, 20, 82), R_ACCENT)
    f.fill(rect(10, 76, 12, 78) | rect(16, 74, 18, 76), R_RUG2)
    f.fill(rect(2, 87, 26, 89), R_TRIM)
    f.fill(rect(9, 83, 9, 86), R_WOOD2)
    f.fill(circle(9, 83, 1.2), R_RUG)
    for x in (15, 19, 23):
        f.set(x, 88, R_RUG)
    f.fill(rect(11, 97, 17, 106), R_WOOD2)
    f.fill(rect(13, 100, 15, 101), R_LAMP)
    # posters, down where the clock isn't: a rocket, and a heart
    f.fill(rect(28, 72, 41, 95), R_FRAME)
    f.fill(rect(29, 73, 40, 94), R_CURT2)
    f.fill(ellipse(34.5, 83, 2.5, 6) | triangle((31.5, 87), (37.5, 87), (34.5, 82)), R_TRIM)
    f.fill(triangle((31, 90), (32.5, 85), (33.5, 90)) | triangle((35.5, 90), (36.5, 85), (38, 90)), R_CURT)
    f.fill(circle(34.5, 81, 1.1), R_ACCENT)
    f.fill(rect(34, 91, 35, 93), R_CURT)
    f.fill(rect(106, 68, 117, 81), R_FRAME)
    f.fill(rect(107, 69, 116, 80), R_RUG2)
    f.fill(circle(109.5, 73, 1.8) | circle(113.5, 73, 1.8) | triangle((107.6, 73.6), (115.4, 73.6), (111.5, 78.5)), R_CURT)
    # the TV on a low console, speakers either side
    f.fill(rect(44, 102, 104, 112), R_WOOD)
    f.fill(rect(44, 102, 104, 102), R_TRIM)
    f.fill(rect(74, 104, 74, 111), R_WOOD2)
    f.fill(rect(50, 98, 58, 101), R_FRAME)
    f.set(57, 99, R_LAMP)
    f.fill(rect(52, 72, 96, 99), R_FRAME)
    f.fill(rect(54, 74, 94, 97), R_WOOD2)  # the screen (scene.cpp plays a game on it)
    for x0 in (45, 99):
        f.fill(rect(x0, 84, x0 + 4, 101), R_FRAME)
        f.fill(circle(x0 + 2, 89, 1.5) | circle(x0 + 2, 96, 1.8), R_WOOD2)
    # a beanbag for the player, a plant by the window
    f.fill({(x, y) for x, y in ellipse(128, 108, 13, 8) if y <= 112}, R_RUG)
    f.fill({(x, y) for x, y in ellipse(124, 104, 6, 3)}, R_CURT)
    f.fill(rect(146, 102, 156, 112), R_WOOD)
    for x, h in ((147, 10), (149, 15), (151, 12), (153, 17), (155, 9)):
        f.fill(rect(x, 101 - h, x, 101), R_PLANT)
    # a rug
    f.fill({(x, y) for x, y in ellipse(84, 117, 34, 4) if y >= FLOOR_Y}, R_RUG2)
    return f, glass, (74, 86), (54, 74, 94, 97)


def room_kitchen():
    f = Frame(ROOM_W, ROOM_H)
    room_base(f, lambda x, y: 58 <= y < 82 and (x % 8 == 0 or y % 8 == 2))  # a tiled wall over the counter
    f.fill(rect(0, 56, 159, 57), R_TRIM)
    glass = room_window(f, 92, 14, 150, 52)
    curtain(f, 88, 12, 34, 6, 30, 1)
    curtain(f, 154, 12, 34, 6, 30, -1)
    f.fill(rect(86, 11, 156, 11), R_WOOD2)
    # a plant on the sill
    f.fill(rect(140, 47, 146, 52), R_ACCENT)
    f.fill(ellipse(143, 43, 5, 4), R_PLANT)
    # shelves with jars, left of the window
    for y in (26, 42):
        f.fill(rect(40, y, 82, y + 1), R_WOOD)
        for i, x in enumerate(range(43, 80, 9)):
            f.fill(rect(x, y - 7, x + 4, y - 1), (R_ACCENT, R_RUG, R_CURT, R_RUG2)[(i + y) % 4])
            f.fill(rect(x, y - 8, x + 4, y - 8), R_FRAME)
    # the pendant lamp
    f.fill(rect(60, 2, 60, 10), R_FRAME)
    f.fill({(x, y) for x, y in ellipse(60, 13, 7, 4) if y <= 13}, R_CURT)
    f.fill(rect(56, 14, 64, 15), R_LAMP)
    # the fridge
    f.fill(rect(4, 34, 32, 112), R_FRAME)
    f.fill(rect(5, 35, 31, 60), R_TRIM)
    f.fill(rect(5, 63, 31, 111), R_TRIM)
    f.fill(rect(27, 44, 28, 56) | rect(27, 68, 28, 84), R_FRAME)
    f.fill(rect(9, 40, 13, 44), R_ACCENT)  # a magnet, and a note
    f.fill(rect(16, 46, 22, 53), R_RUG2)
    # the counter: cupboards under a worktop, with the stove in the middle
    f.fill(rect(36, 82, 159, 84), R_TRIM)
    f.fill(rect(36, 85, 159, 112), R_WOOD)
    for x0 in range(38, 158, 24):
        f.fill(rect(x0, 88, x0 + 20, 109) - rect(x0 + 1, 89, x0 + 19, 108), R_WOOD2)
        f.fill(rect(x0 + 9, 97, x0 + 11, 98), R_TRIM)
    f.fill(rect(86, 85, 108, 112), R_FRAME)  # the oven
    f.fill(rect(89, 92, 105, 106), R_WALL2)
    f.fill(rect(89, 88, 105, 89), R_TRIM)
    f.fill(rect(88, 80, 96, 81) | rect(99, 80, 106, 81), R_FRAME)  # the burners
    f.fill(rect(100, 74, 105, 79), R_ACCENT)  # a pot on one
    f.fill(rect(99, 73, 106, 73) | rect(107, 76, 108, 76), R_FRAME)
    f.fill(rect(120, 78, 134, 81), R_RUG2)  # a bowl of fruit
    f.fill({(123, 76), (124, 76), (127, 75), (128, 75), (131, 76), (130, 76)}, R_CURT)
    # a mat
    f.fill({(x, y) for x, y in ellipse(84, 117, 30, 4) if y >= FLOOR_Y}, R_RUG)
    f.fill({(x, y) for x, y in ellipse(84, 117, 30, 4) - ellipse(84, 117, 27, 2.6) if y >= FLOOR_Y}, R_RUG2)
    return f, glass, (60, 15)


ROOMS = {"living": room_living, "bedroom": room_bedroom, "dining": room_dining, "game": room_game,
         "kitchen": room_kitchen}  # same order as enum Room
GAME_X = 238  # screen x of the middle of the spot where the pet plays (the game room)
PETBED_X = 204  # screen x of the bedroom's pet bed (its middle)


def rgb565(c):
    r, g, b = c
    return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)


EXTRAS = []  # dishes, drinks and hats a pack adds: (kind 0-2, tags, label, name, (w, h, ax, ay, rows)); tools/prop_art.py
PROP_OVERRIDES = {}  # prop name -> function, like PROPS; only for a pack (tools/mine/pets_mine.py sets these)
PACK_ACTS = 24        # room for more animations without changing the format
FALLBACK = "polar_bear"


def deflate(data, ref=None):
    """Raw deflate; with ref, the frame is compressed against it (the board inflates it right after
    the reference frame in one buffer, so matches can reach back into it)."""
    import zlib
    c = zlib.compressobj(9, zlib.DEFLATED, -15, 9, zlib.Z_DEFAULT_STRATEGY, ref) if ref else zlib.compressobj(9, zlib.DEFLATED, -15)
    out = c.compress(data) + c.flush()
    d = zlib.decompressobj(-15, ref) if ref else zlib.decompressobj(-15)
    assert d.decompress(out) == data
    return out


def frame_refs(entries):
    """Each frame's reference: the pet's first frame for an animation's first frame, the animation's
    first frame for the rest, none for the pet's first frame. About a third of the size of plain deflate."""
    refs = []
    for first, count, _ in entries:
        refs += [0xFFFF if first == 0 else 0] + [first] * (count - 1)
    return refs


def pet_frames(sp):
    """Every frame (4-bit packed), the anchor points, and (first, count, ms) per animation."""
    if "drawn" in sp:  # drawn in Aseprite (pal_art.py)
        return sp["drawn"]
    anims = animations(sp)
    assert set(anims) == set(ACTS), set(anims) ^ set(ACTS)
    frames, anch, entries, first = [], [], [], 0
    for act in ACTS:
        for pose, _ in anims[act]:
            fr = draw_pet(sp, pose)
            anch += fr.anch
            frames.append(bytes((fr.px[y][x] << 4) | fr.px[y][x + 1] for y in range(H) for x in range(0, W, 2)))
        entries.append((first, len(anims[act]), [ms for _, ms in anims[act]]))
        first += len(anims[act])
    return frames, anch, entries


def skyline_bytes():
    """The Las Vegas skyline as the board reads it: 4-bit classes, two pixels a byte."""
    f, data = skyline(), bytearray()
    for y in range(SKY_ROWS):
        for x in range(0, SKY_W, 2):
            data.append((f.px[y][x] << 4) | f.px[y][x + 1])
    return bytes(data)


def room_bytes(fn):
    """A room's pixels as the board reads them, and the rest of what room_*() returns."""
    f, *rest = fn()
    data = bytearray()
    for y in range(ROOM_H):
        for x in range(0, ROOM_W, 2):
            data.append((f.px[y][x] << 4) | f.px[y][x + 1])
    return bytes(data), rest


def pack_bytes(species, label, overrides=None, cities=(), art=False):
    """The asset pack (format in src/pack.h): header, pet records, frames, prop overrides, cities,
    and with art=True the Las Vegas skyline and the rooms (a built-in pack goes without)."""
    import struct
    import zlib
    HDR, REC = 64, 112 + PACK_ACTS * 22
    keys = list(species)
    blob = bytearray(HDR + REC * len(keys))
    recs = []
    for key in keys:
        sp = species[key]
        frames, anch, entries = pet_frames(sp)
        anch_off = len(blob)
        blob += struct.pack(f"<{len(anch)}b", *anch)
        while len(blob) % 4:
            blob.append(0)
        refs = frame_refs(entries)
        refs_off = len(blob)
        blob += struct.pack(f"<{len(refs)}H", *refs)
        while len(blob) % 4:
            blob.append(0)
        table_off = len(blob)
        blob += bytes(4 * (len(frames) + 1))
        offs = []
        for fr, ref in zip(frames, refs):
            offs.append(len(blob))
            blob += deflate(fr, frames[ref] if ref != 0xFFFF else None)
        offs.append(len(blob))
        struct.pack_into(f"<{len(offs)}I", blob, table_off, *offs)
        # talks: {the other one's key: [(what this one says, the answer), ...]}, for two who live together
        talks = [(f"{zlib.crc32(k.encode()):08x}", a, b) for k, two in sp.get("talks", {}).items() if k in species for a, b in two]
        assert all(len(s) < 40 for t in talks for s in t), f"{key}: a line in talks is too long (39 letters at most)"
        lines = "\0".join([*sp.get("lines", []), *(s for t in talks for s in t)]).encode("cp437") + b"\0"
        lines_off = len(blob)
        blob += lines
        while len(blob) % 4:
            blob.append(0)
        recs.append((sp, entries, len(frames), anch_off, table_off, lines_off, len(sp.get("lines", [])), len(talks), refs_off))
    for i, (sp, entries, nfr, anch_off, table_off, lines_off, nlines, ntalks, refs_off) in enumerate(recs):
        pal = [rgb565(c) for c in palette(sp)]
        flags = (1 if sp.get("no_scarf") else 0) | (2 if sp.get("kid") else 0)  # pack.h: 2 is a person
        rec = struct.pack("<24s12s16s16HBBBBHHIIIII", sp["name"].encode()[:23], sp["nick"].encode()[:11],
                          sp.get("group", "Originals").encode()[:15], *pal, flags, ntalks, nlines,
                          len(ACTS), nfr, 0, anch_off, table_off, lines_off, refs_off, zlib.crc32(keys[i].encode()))
        acts = b"".join(struct.pack("<HBB9H", first, count, 0, *(ms + [0] * (9 - len(ms)))) for first, count, ms in entries)
        acts += bytes(22 * (PACK_ACTS - len(entries)))
        assert len(rec) == 112 and len(acts) == PACK_ACTS * 22
        blob[HDR + REC * i:HDR + REC * (i + 1)] = rec + acts
    # prop overrides: drawn with the app's palette, in place of the app's own prop of that name
    names = list(all_props())
    ov = []
    for name, fn in (overrides or {}).items():
        f, (ax, ay) = fn()[:2]
        pts = [(x, y) for y in range(f.h) for x in range(f.w) if f.px[y][x]]
        x0, x1 = min(x for x, _ in pts), max(x for x, _ in pts)
        y0, y1 = min(y for _, y in pts), max(y for _, y in pts)
        px = bytes(f.px[y][x] for y in range(y0, y1 + 1) for x in range(x0, x1 + 1))
        ov.append((names.index(name), x1 - x0 + 1, y1 - y0 + 1, ax - x0, ay - y0, len(blob)))
        blob += px
    while len(blob) % 4:
        blob.append(0)
    props_off = len(blob)
    for idx, w, h, ax, ay, off in ov:
        blob += struct.pack("<HBBbbHI", idx, w, h, ax, ay, 0, off)
    # cities: 176-byte records, then each one's skyline (raw, so the board reads it straight from flash)
    cities_off = len(blob)
    blob += bytes(176 * len(cities))
    for i, key in enumerate(cities):
        c, data = city_record(key)
        sky_off = len(blob)
        blob += data
        cols = b"".join(struct.pack("<BBBBBBH", k, *rgb, round(d * 255), round(n * 255), 0) for k, (rgb, d, n) in c.get("colors", {}).items())
        beam = c.get("beam", (0, 0))
        rec = struct.pack("<24sIhhHBBB3xI", c["name"].encode()[:23], zlib.crc32(key.encode()), round(c["lat"] * 100), round(c["lon"] * 100),
                          c.get("flags", 0), beam[0], beam[1], len(c.get("colors", {})), sky_off) + cols
        blob[cities_off + 176 * i:cities_off + 176 * i + len(rec)] = rec
    art_off = 0
    if art:  # u32 skyline, u8 rooms, 3 bytes 0, u32 per room; each one raw, read straight from flash
        art_off = len(blob)
        blob += bytes(8 + 4 * len(ROOMS))
        blob += bytes(4 if EXTRAS else 0)  # where the extras are
        struct.pack_into("<IBBB", blob, art_off, len(blob), len(ROOMS), 1, len(EXTRAS))  # 1: each room has its RoomArt
        blob += skyline_bytes()
        for i, (name, fn) in enumerate(ROOMS.items()):
            struct.pack_into("<I", blob, art_off + 8 + 4 * i, len(blob))
            px, (glass, lamp, *scr) = room_bytes(fn)
            day, night = ROOM_PALS[name]
            blob += px + bytes([*glass, *lamp, *(scr[0] if scr else (0, 0, 0, 0)), *(v for c in day for v in c), *(v for c in night for v in c)])
            while len(blob) % 4:
                blob.append(0)
        if EXTRAS:
            assert len(EXTRAS) <= 24, "a pack takes 24 extras at most"
            pix = []
            for *_, (ew, eh, eax, eay, erows) in EXTRAS:
                pix.append(len(blob))
                blob += bytes(v for r in erows for v in r)
            while len(blob) % 4:
                blob.append(0)
            struct.pack_into("<I", blob, art_off + 8 + 4 * len(ROOMS), len(blob))
            for eoff, (ekind, etags, elabel, ename, (ew, eh, eax, eay, erows)) in zip(pix, EXTRAS):
                blob += struct.pack("<BBBBbb2xI20s32s", ekind, etags, ew, eh, eax, eay, eoff, elabel.encode("cp437")[:19], ename.encode("cp437")[:31])
    props_hash = zlib.crc32(",".join(names).encode())
    struct.pack_into("<4sHHII", blob, 0, b"CYDP", 2, len(keys), len(blob), 0)
    struct.pack_into("<IIHHII24sI", blob, 16, HDR, props_off, len(ov), len(cities), cities_off, props_hash, label.encode()[:23], art_off)
    struct.pack_into("<I", blob, 12, zlib.crc32(bytes(blob[16:])))
    return bytes(blob)


def build_pack(path: Path, label):
    data = pack_bytes(SPECIES, label, PROP_OVERRIDES, list(CITIES), art=True)
    path.parent.mkdir(parents=True, exist_ok=True)
    if not path.exists() or path.read_bytes() != data:
        path.write_bytes(data)
    path.with_suffix(".names").write_text("".join(f'{sp["nick"]}\t{sp.get("group", "Originals")}\n' for sp in SPECIES.values()))
    print(f"pack {path.name}: {len(SPECIES)} pets, {len(CITIES)} cities, {len(data)} bytes")


def build(out: Path):
    data = pack_bytes({FALLBACK: SPECIES[FALLBACK]}, "built-in")
    L = ["// Generated by tools/make_pixel_pets.py. Do not edit.", "#pragma once", "#include <stdint.h>", "",
         "// A one-pet asset pack (the format is in pack.h), for a board without one in its partition.",
         f"static const uint8_t FALLBACK_PACK[{len(data)}] __attribute__((aligned(4))) = {{"]
    for i in range(0, len(data), 32):
        L.append("  " + ", ".join(f"0x{v:02X}" for v in data[i:i + 32]) + ",")
    L += ["};", ""]
    (out / "fallback_pack.h").write_text("\n".join(L))
    print(f"fallback pet: {len(data)} bytes")
    build_props(out)


def build_props(out: Path):
    props = all_props()
    names = list(props)
    L = ["// Generated by tools/make_pixel_pets.py. Do not edit.", "#pragma once", "#include <stdint.h>", "",
         "enum PropId : uint8_t {"] + [f"  PROP_{n.upper()}," for n in names] + ["  PROP_COUNT", "};", "",
         f"#define PROP_BLINK1 {P_BLINK1}", f"#define PROP_BLINK2 {P_BLINK2}",
         "// CRC-32 of the prop names in order: a pack's prop overrides apply only when it matches.",
         f"#define PROPS_HASH 0x{__import__('zlib').crc32(','.join(names).encode()):08X}u",
         "#ifdef PROPS_DATA", "// w, h, anchor x, anchor y (the pixel placed at the given point), palette indices",
         "struct PropImg { uint8_t w, h; int8_t ax, ay; const uint8_t *px; };",
         f"static const uint16_t PROP_PAL[{len(PROP_PAL)}] = {{" + ", ".join(f"0x{rgb565(c):04X}" for c in PROP_PAL) + "};"]
    for n in names:
        w, h, ax, ay, rows = props[n]
        flat = [i for r in rows for i in r]
        L.append(f"static const uint8_t PROPPX_{n}[] = {{" + ", ".join(map(str, flat)) + "};")
    L.append("static const PropImg PROPS[PROP_COUNT] = {")
    for n in names:
        w, h, ax, ay, _ = props[n]
        L.append(f"  {{{w}, {h}, {ax}, {ay}, PROPPX_{n}}},")
    L += ["};", "#endif", ""]
    (out / "pixel_props.h").write_text("\n".join(L))

    names = SKY_NAMES
    L = ["// Generated by tools/make_pixel_pets.py. Do not edit.", "#pragma once", "#include <stdint.h>", "",
         "// The Las Vegas skyline: 4-bit classes, colored for the time of day by scene.cpp. Its pixels",
         "// are in the asset pack (pack.h), like the other cities'.",
         f"#define SKY_W {SKY_W}", f"#define SKY_Y0 {SKY_Y0}", f"#define SKY_ROWS {SKY_ROWS}",
         f"#define BEAM_X {BEAM_X}", f"#define BEAM_Y {BEAM_Y}",
         f"#define SPHERE_X {SPHERE_X}f", f"#define SPHERE_Y {SPHERE_Y}f", f"#define SPHERE_R {SPHERE_R}f",
         "enum SkyClass : uint8_t { " + ", ".join(f"S_{n}" for n in names) + ", S_COUNT };", ""]
    (out / "skyline.h").write_text("\n".join(L))
    print(f"{len(props)} props")

    L = ["// Generated by tools/make_pixel_pets.py. Do not edit.", "#pragma once", "#include <stdint.h>", "",
         "// Rooms: 4-bit classes over the outdoor view (class 0 is the window), colored by scene.cpp.",
         "// Their pixels are in the asset pack (pack.h), in this order.",
         f"#define ROOM_W {ROOM_W}", f"#define ROOM_H {ROOM_H}", f"#define PETBED_X {PETBED_X}", f"#define GAME_X {GAME_X}",
         "enum RoomClass : uint8_t { " + ", ".join(f"R_{n}" for n in R_NAMES) + ", R_COUNT };",
         "#ifdef ROOMS_DATA",
         "// scr: a screen that plays a game (0s: none)",
         "struct RoomArt { uint8_t gx0, gy0, gx1, gy1, lampX, lampY, sx0, sy0, sx1, sy1; uint8_t day[16][3], night[16][3]; };"]
    defs = []
    for name, fn in ROOMS.items():
        _, ((gx0, gy0, gx1, gy1), (lx, ly), *scr) = room_bytes(fn)
        sx0, sy0, sx1, sy1 = scr[0] if scr else (0, 0, 0, 0)
        day, night = ROOM_PALS[name]
        pal = lambda cs: "{" + ", ".join("{%d, %d, %d}" % c for c in cs) + "}"
        defs.append(f"  {{{gx0}, {gy0}, {gx1}, {gy1}, {lx}, {ly}, {sx0}, {sy0}, {sx1}, {sy1}, {pal(day)}, {pal(night)}}},  // {name}")
    L += ["static const RoomArt ROOMS[] = {"] + defs + ["};", "#endif", ""]
    (out / "rooms.h").write_text("\n".join(L))
    print(f"{len(ROOMS)} rooms")


def add_drawn(folder: Path):
    """Pals drawn in Aseprite: folder/<key>.aseprite with <key>.json (tools/pal_art.py)."""
    import pal_art
    for path in sorted(folder.glob("*.ase*")) if folder.is_dir() else []:
        if path.stem in SPECIES:
            sys.exit(f"{path}: there's already a pal called {path.stem!r}; rename the file")
        SPECIES[path.stem] = pal_art.species(path, ACTS, W, H)
        print(f"drawn pal {path.stem}: {SPECIES[path.stem]['nick']}")


def add_drawn_props(folder: Path):
    """Props drawn in Aseprite: folder/<prop name>.aseprite (tools/prop_art.py). They win over the others."""
    import prop_art
    PROP_OVERRIDES.update(prop_art.overrides(folder, sys.modules[__name__]))


def add_extras(folder: Path):
    """New dishes, drinks and hats drawn in Aseprite: folder/<name>.aseprite with <name>.json (tools/prop_art.py)."""
    import prop_art
    EXTRAS.extend(prop_art.extras(folder, sys.modules[__name__]))


def add_drawn_rooms(folder: Path):
    """Rooms drawn in Aseprite: folder/<room>.aseprite (tools/room_art.py). They go in the pack with their colors."""
    import room_art
    room_art.use(folder, sys.modules[__name__])


def use_mine():
    """Load tools/mine/pets_mine.py and let it change this module. False if there is none."""
    import importlib.util
    path = Path(__file__).resolve().parent / "mine" / "pets_mine.py"
    if not path.exists():
        return False
    spec = importlib.util.spec_from_file_location("pets_mine", path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    mod.customize(sys.modules[__name__])
    return True


if __name__ == "__main__":
    args = [a for a in sys.argv[1:] if a != "--mine"]
    mine = "--mine" in sys.argv and use_mine()
    if "--mine" in sys.argv and not mine:
        sys.exit("no tools/mine/pets_mine.py")
    if args[0] == "preview":
        preview(Path(args[1]))
    elif args[0] == "build":
        build(Path(args[1]) if len(args) > 1 else Path("src"))
    elif args[0] == "pack":
        here = Path(__file__).resolve().parent
        sys.path.insert(0, str(here))
        add_drawn(here.parent / "pals")
        add_drawn_props(here.parent / "props")
        add_drawn_rooms(here.parent / "rooms")
        add_extras(here.parent / "extras")
        if mine:
            add_extras(here / "mine" / "extras")
            add_drawn(here / "mine" / "pals")
            add_drawn_props(here / "mine" / "props")
            add_drawn_rooms(here / "mine" / "rooms")
        build_pack(Path(args[1]), "private" if mine else "public")
