"""Reads and writes Aseprite files (.aseprite, .ase), as much as the pal tools need.

The format: https://github.com/aseprite/aseprite/blob/main/docs/ase-file-specs.md
Reading takes indexed and RGBA sprites, layers (with groups), linked cels, tags, frame durations
and the palette; tilemaps, slices and user data are skipped. Writing makes an indexed sprite.
"""
import struct
import zlib

HEADER, FRAME = 0xA5E0, 0xF1FA
C_OLD_PAL4, C_OLD_PAL11, C_LAYER, C_CEL, C_TAGS, C_PALETTE = 0x0004, 0x0011, 0x2004, 0x2005, 0x2018, 0x2019
VISIBLE, EDITABLE, REFERENCE = 1, 2, 64


class Layer:
    def __init__(self, name, flags=VISIBLE | EDITABLE, kind=0, level=0, opacity=255):
        self.name, self.flags, self.kind, self.level, self.opacity = name, flags, kind, level, opacity
        self.parent = None  # index of the group it's in

    @property
    def visible(self):
        return bool(self.flags & VISIBLE)

    @property
    def reference(self):
        return bool(self.flags & REFERENCE)


class Sprite:
    """depth 8: cel pixels are palette indexes; depth 32: (r, g, b, a) tuples."""

    def __init__(self, w, h, depth=8):
        self.w, self.h, self.depth = w, h, depth
        self.transparent = 0
        self.palette = []      # [(r, g, b, a, name or "")]
        self.layers = []       # bottom first
        self.durations = []    # ms per frame
        self.tags = []         # [(name, first, last)]
        self.cels = {}         # (layer, frame) -> (x, y, w, h, pixels as a flat list)

    def frames(self):
        return len(self.durations)

    def cel_pixel(self, layer, frame, x, y):
        """The pixel of one layer in one frame, or None where it's empty."""
        c = self.cels.get((layer, frame))
        if not c:
            return None
        cx, cy, cw, ch, px = c
        if not (cx <= x < cx + cw and cy <= y < cy + ch):
            return None
        v = px[(y - cy) * cw + (x - cx)]
        if self.depth == 8:
            return None if v == self.transparent and not self.layers[layer].flags & 8 else v
        return None if v[3] == 0 else v

    def shown(self, layer):
        """Visible, with every group it's in visible too."""
        while layer is not None:
            if not self.layers[layer].visible:
                return False
            layer = self.layers[layer].parent
        return True


def _string(b, o):
    n = struct.unpack_from("<H", b, o)[0]
    return b[o + 2:o + 2 + n].decode("utf-8", "replace"), o + 2 + n


def read(path):
    b = open(path, "rb").read()
    size, magic, nframes, w, h, depth, flags = struct.unpack_from("<IHHHHHI", b, 0)
    if magic != HEADER:
        raise ValueError(f"{path} isn't an Aseprite file")
    if depth not in (8, 32):
        raise ValueError(f"{path} is a grayscale sprite: switch it to Indexed (Sprite > Color Mode > Indexed)")
    s = Sprite(w, h, depth)
    s.transparent = b[28]
    opacity_valid = flags & 1
    o = 128
    links, old_pal = [], []
    for f in range(nframes):
        fsize, fmagic, old_n, ms, _, new_n = struct.unpack_from("<IHHHHI", b, o)
        if fmagic != FRAME:
            raise ValueError(f"{path}: frame {f + 1} is damaged")
        s.durations.append(ms)
        n = new_n or old_n
        c = o + 16
        for _ in range(n):
            csize, ctype = struct.unpack_from("<IH", b, c)
            d = c + 6
            if ctype == C_LAYER:
                lflags, kind, level, _, _, _, op = struct.unpack_from("<HHHHHHB", b, d)
                name, _ = _string(b, d + 16)
                layer = Layer(name, lflags, kind, level, op if opacity_valid else 255)
                for k in range(len(s.layers) - 1, -1, -1):  # the group it's in: the last layer one level up
                    if s.layers[k].level == level - 1 and s.layers[k].kind == 1:
                        layer.parent = k
                        break
                    if s.layers[k].level < level - 1:
                        break
                s.layers.append(layer)
            elif ctype == C_CEL:
                li, x, y, op, ctype2 = struct.unpack_from("<HhhBH", b, d)
                e = d + 16
                if ctype2 == 1:
                    links.append((li, f, struct.unpack_from("<H", b, e)[0]))
                elif ctype2 in (0, 2):
                    cw, ch = struct.unpack_from("<HH", b, e)
                    raw = b[e + 4:c + csize]
                    if ctype2 == 2:
                        raw = zlib.decompress(raw)
                    if depth == 8:
                        px = list(raw[:cw * ch])
                    else:
                        px = [tuple(raw[i:i + 4]) for i in range(0, cw * ch * 4, 4)]
                    s.cels[(li, f)] = (x, y, cw, ch, px)
            elif ctype == C_TAGS:
                ntags = struct.unpack_from("<H", b, d)[0]
                t = d + 10
                for _ in range(ntags):
                    first, last = struct.unpack_from("<HH", b, t)
                    name, t = _string(b, t + 17)
                    s.tags.append((name, first, last))
            elif ctype == C_PALETTE:
                total, first, last = struct.unpack_from("<III", b, d)
                while len(s.palette) < total:
                    s.palette.append((0, 0, 0, 255, ""))
                p = d + 20
                for i in range(first, last + 1):
                    eflags, r, g, bl, a = struct.unpack_from("<HBBBB", b, p)
                    p += 6
                    name = ""
                    if eflags & 1:
                        name, p = _string(b, p)
                    s.palette[i] = (r, g, bl, a, name)
            elif ctype in (C_OLD_PAL4, C_OLD_PAL11):  # files from old versions; used only without a new one
                packets = struct.unpack_from("<H", b, d)[0]
                p, i = d + 2, 0
                for _ in range(packets):
                    skip, count = b[p], b[p + 1] or 256
                    p, i = p + 2, i + skip
                    for _ in range(count):
                        r, g, bl = b[p:p + 3]
                        if ctype == C_OLD_PAL11:  # 0-63
                            r, g, bl = r * 255 // 63, g * 255 // 63, bl * 255 // 63
                        old_pal.extend([(0, 0, 0, 255, "")] * (i + 1 - len(old_pal)))
                        old_pal[i] = (r, g, bl, 255, "")
                        i, p = i + 1, p + 3
            c += csize
        o += fsize
    if not s.palette:
        s.palette = old_pal
    for li, f, src in links:
        if (li, src) in s.cels:
            s.cels[(li, f)] = s.cels[(li, src)]
    return s


def _chunk(kind, data):
    return struct.pack("<IH", len(data) + 6, kind) + data


def _str(t):
    e = t.encode("utf-8")
    return struct.pack("<H", len(e)) + e


def write(path, s):
    """An indexed sprite: cels are full-size lists of palette indexes (or missing for empty)."""
    assert s.depth == 8
    frames = []
    for f in range(s.frames()):
        chunks = []
        if f == 0:
            pal = b"".join(struct.pack("<HBBBB", 1 if name else 0, r, g, b, a) + (_str(name) if name else b"")
                           for r, g, b, a, name in s.palette)
            chunks.append(_chunk(C_PALETTE, struct.pack("<III8x", len(s.palette), 0, len(s.palette) - 1) + pal))
            for L in s.layers:
                chunks.append(_chunk(C_LAYER, struct.pack("<HHHHHHB3x", L.flags, L.kind, L.level, 0, 0, 0, L.opacity) + _str(L.name)))
            if s.tags:
                t = b"".join(struct.pack("<HHBH6x3Bx", first, last, 0, 0, 0, 0, 0) + _str(name) for name, first, last in s.tags)
                chunks.append(_chunk(C_TAGS, struct.pack("<H8x", len(s.tags)) + t))
        for li in range(len(s.layers)):
            c = s.cels.get((li, f))
            if not c:
                continue
            x, y, w, h, px = c
            data = struct.pack("<HhhBHh5x", li, x, y, 255, 2, 0) + struct.pack("<HH", w, h) + zlib.compress(bytes(px), 9)
            chunks.append(_chunk(C_CEL, data))
        body = b"".join(chunks)
        n = len(chunks)
        frames.append(struct.pack("<IHHHHI", 16 + len(body), FRAME, min(n, 0xFFFF), s.durations[f], 0, n) + body)
    body = b"".join(frames)
    header = struct.pack("<IHHHHHIHII", 128 + len(body), HEADER, s.frames(), s.w, s.h, 8, 1, 100, 0, 0)
    header += struct.pack("<B3xHBBhhHH", s.transparent, len(s.palette), 1, 1, 0, 0, 0, 0)
    header += bytes(128 - len(header))
    with open(path, "wb") as f:
        f.write(header + body)
