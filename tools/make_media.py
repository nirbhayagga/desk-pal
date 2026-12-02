#!/usr/bin/env python3
"""The screenshots and GIFs in docs/media, made with the desktop app's public build, so they show
the public pals and made-up dates, and nothing from anyone's own board.

    cmake -S desktop -B build/desktop && cmake --build build/desktop
    python3 -I -B tools/make_media.py [NAME ...]

Each picture is a script for `desk-pal --headless` (desktop/README.md): a fresh start, the
welcome letter put away, then the scene. With names, it makes only those. GIFs need Pillow.
"""
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "docs" / "media"
APP = next((p for p in (ROOT / "build" / "desktop" / n for n in ("desk-pal", "desk-pal.exe",
            "Desk Pal.app/Contents/MacOS/Desk Pal")) if p.exists()), None)

# Every scene: its time, the welcome letter read (and the tour after it closed), a date to count from.
START = """
letter 0
wait 800
close
wait 600
close
wait 400
api save {"since":"2024-03-02"}
"""


def scene(when, skin, wx, room=0, extra=""):
    # The firmware gives a pal 15 s to walk out to a new room, so wait past that.
    return f"time {when}\n{START}skin {skin}\nwx {wx}\nroom {room}\nwait 18000\n{extra}"


# Pals in the public pack: 0 Snowball, 1 Pepper, 2 Bandit, 3 Mango, 4 Mochi, 5 Jackpot, 6 Biscuit, 7 Fuzz.
SHOTS = {
    "day": scene("2026-11-28 13:10:00", 0, "0 72 73 47 0"),
    "sunset": scene("2026-11-28 16:35:00", 6, "1 64 73 47 0"),
    "night": scene("2026-11-28 21:20:00", 2, "0 55 67 47 0"),
    "rain": scene("2026-11-28 15:00:00", 3, "61 58 64 47 80"),
    "christmas": scene("2026-12-24 19:40:00", 0, "0 41 47 35 0"),
    "halloween": scene("2026-10-31 20:40:00", 2, "0 62 70 51 0"),
    "menu": scene("2026-11-28 13:00:00", 4, "0 72 73 47 0", extra="menu\nwait 600\n"),
    "dress-up": scene("2026-11-28 13:00:00", 4, "0 72 73 47 0", extra="dress\nwait 600\n"),
    # The keyboard: M (shift is on for the first letter), o, c, h, i.
    "rename": scene("2026-11-28 16:40:00", 4, "1 64 73 47 0",
                    extra="rename\nwait 400\n" + "".join(f"tap {x} {y}\nwait 200\n" for x, y in
                                                         ((255, 104), (271, 48), (127, 104), (191, 76), (239, 48))) + "wait 400\n"),
}
GIFS = {  # name: (scene, frames, ms apart)
    "night": (scene("2026-11-28 21:20:00", 2, "0 55 67 47 0"), 100, 40),
    "christmas": (scene("2026-12-24 19:40:00", 0, "0 41 47 35 0"), 100, 40),
    "newyear": (scene("2026-12-31 23:59:57", 5, "0 48 52 38 0").replace("wait 18000", "wait 2500"), 100, 40),
}


def run(script, work):
    path = work / "script.txt"
    path.write_text(script)
    r = subprocess.run([str(APP), "--headless", str(path)], cwd=work, capture_output=True, text=True, timeout=600)
    if r.returncode:
        sys.exit(f"desk-pal failed:\n{r.stdout[-2000:]}{r.stderr[-2000:]}")


def make_gif(frames, out, ms):
    from PIL import Image  # same steps as tools/make_gif.py: one palette for every frame
    imgs = [Image.open(p).convert("RGB") for p in frames]
    sheet = Image.new("RGB", (imgs[0].width, imgs[0].height * min(8, len(imgs))))
    for i, f in enumerate(imgs[:: max(1, len(imgs) // 8)][:8]):
        sheet.paste(f, (0, i * f.height))
    pal = sheet.quantize(colors=255, method=Image.Quantize.MEDIANCUT)
    q = [f.quantize(palette=pal, dither=Image.Dither.NONE) for f in imgs]
    q[0].save(out, save_all=True, append_images=q[1:], duration=ms, loop=0, optimize=False, disposal=1)


def main():
    if not APP:
        sys.exit("Build the desktop app first: cmake -S desktop -B build/desktop && cmake --build build/desktop")
    want = set(sys.argv[1:])
    OUT.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        for name, script in SHOTS.items():
            if want and name not in want:
                continue
            run(script + f"shot {name}.png 2\n", work)
            shutil.move(work / f"{name}.png", OUT / f"{name}.png")  # /tmp may be another disk
            print(f"docs/media/{name}.png")
        for name, (script, n, ms) in GIFS.items():
            if want and name not in want:
                continue
            run(script + f"frames frame {n} {ms} 2\n", work)
            frames = sorted(work.glob("frame-*.png"))
            make_gif(frames, OUT / f"{name}.gif", ms)
            for f in frames:
                f.unlink()
            print(f"docs/media/{name}.gif, {(OUT / f'{name}.gif').stat().st_size // 1024} KB")


if __name__ == "__main__":
    main()
