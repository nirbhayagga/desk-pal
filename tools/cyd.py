#!/usr/bin/env python3
"""Talk to the CYD over USB: send test commands and take screenshots, in one session.

    ~/.platformio/penv/bin/python -I tools/cyd.py "time 2026-12-25 20:30" "wx 61 50" wait:2 shot:xmas.png

Each argument is a command for the board (listed above runCommand() in src/main.cpp), or:
  wait:SECONDS
  shot:FILE.png        a screenshot (about 15 s at 115200 baud, 2 s after fast)
  fast                 switch the board and this tool to 921600 baud
  anim:DIR:FRAMES:MS   FRAMES frames MS apart, saved as DIR/frame000.png...; tools/make_gif.py
                       turns them into a GIF (about 0.7 s per frame after fast)
Opening the port resets the board, so this waits for it to come back online and fetch the
weather first.
"""
import os
import struct
import sys
import time
import zlib

import serial

PORT = "/dev/ttyUSB0"


def open_port():
    s = serial.Serial()
    s.port, s.baudrate, s.timeout = PORT, 115200, 0.2
    s.dtr = s.rts = False
    s.open()
    buf, start = b"", time.time()
    while time.time() - start < 30:  # back online, with the time and the weather
        buf += s.read(512)
        if b"weather:" in buf:
            break
    time.sleep(5)  # the first time sync would undo a "time" command sent before it
    s.reset_input_buffer()
    return s


def send(s, cmd, wait=0.8):
    s.write((cmd + "\n").encode())
    end, out = time.time() + wait, b""
    while time.time() < end:
        out += s.read(512)
    return out.decode(errors="replace").strip()


def write_png(path, w, h, rgb):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)
    raw = b"".join(b"\x00" + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def to_rgb(data):
    rgb = bytearray()
    for k in range(0, len(data), 2):
        v = (data[k] << 8) | data[k + 1]  # the sprite stores RGB565 high byte first
        rgb += bytes(((v >> 11) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31))
    return bytes(rgb)


def header(s, cmd, tag):
    s.reset_input_buffer()
    s.write(cmd.encode() + b"\n")
    buf, deadline = b"", time.time() + 10
    while True:
        buf += s.read(512)
        i = buf.find(tag + b" ")
        if i >= 0 and buf.find(b"\n", i) >= 0:
            break
        if time.time() > deadline:
            sys.exit("no answer from the board")
    j = buf.index(b"\n", i)
    return list(map(int, buf[i + len(tag) + 1:j].split())), buf[j + 1:]


def read_exact(s, have, need, secs=120):
    data, deadline = have, time.time() + secs
    while len(data) < need:
        data += s.read(min(65536, need - len(data)))
        if time.time() > deadline:
            sys.exit(f"cut short: {len(data)} of {need} bytes")
    return data[:need], data[need:]


def shot(s, path):
    (w, h, split), rest = header(s, "shot", b"SHOT")  # rows split..h-1 come first, then 0..split-1
    data, _ = read_exact(s, rest, w * h * 2)
    band = (h - split) * w * 2
    write_png(path, w, h, to_rgb(data[band:] + data[:band]))
    print(path)


def anim(s, out_dir, frames, ms):
    (w, h, split, n), rest = header(s, f"anim {frames} {ms}", b"ANIM")
    top, rest = read_exact(s, rest, split * w * 2)
    top = to_rgb(top)
    os.makedirs(out_dir, exist_ok=True)
    for k in range(n):
        band, rest = read_exact(s, rest, (h - split) * w * 2)
        write_png(os.path.join(out_dir, f"frame{k:03d}.png"), w, h, top + to_rgb(band))
    print(f"{out_dir}: {n} frames, {ms} ms apart")


if __name__ == "__main__":
    port = open_port()
    for arg in sys.argv[1:]:
        if arg.startswith("shot:"):
            shot(port, arg[5:])
        elif arg.startswith("wait:"):
            time.sleep(float(arg[5:]))
        elif arg == "fast":
            print(send(port, "baud 921600", 0.3))
            port.baudrate = 921600
            time.sleep(0.2)
        elif arg.startswith("anim:"):
            d, n, ms = arg[5:].rsplit(":", 2)
            anim(port, d, int(n), int(ms))
        else:
            print(send(port, arg))
