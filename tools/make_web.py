"""Builds the public web flasher into .pio/web/ (deploying it: web/README.md).

    pio run -e site      # or: pio run -e public, without --ota
    python3 -I -B tools/make_web.py --ota [--repo URL]

--ota takes the site build (platformio.ini env:site), which checks the site itself for updates,
and adds them: the app, the art pack and a signed manifest in .pio/web/<channel>/, staged by
tools/ota_publish.py with your key. Without it, the public build goes up, which never updates.

Copies the public build's bootloader, partition table, boot_app0, app and art pack, each as its
own part, and writes a manifest for ESP Web Tools, the page (web/index.html) and the screenshots
in docs/media. The parts are never merged into one image: merging fills the gaps between them,
and the gap after the partition table is where the board keeps its settings (nvs, 0x9000), so an
update would wipe them. ESP Web Tools writes the parts as they are, so the bootloader's header
has to name the flash settings already (PlatformIO's does: DIO, 40 MHz, 4 MB; checked below).

Then it checks that nothing personal got in: a string from src/secrets.h (every profile's, see
tools/profile.py) that no tracked file has, a line of letters/letters.txt, or the name of a pal only the private pack has, anywhere in
the image, the pack or the page, stops it with the name of what leaked (never the value).
"""
import argparse
import hashlib
import json
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PACK = ROOT / ".pio" / "packs" / "public.bin"
OUT = ROOT / ".pio" / "web"
BOOT_APP0 = Path.home() / ".platformio" / "packages" / "framework-arduinoespressif32" / "tools" / "partitions" / "boot_app0.bin"
ESP_WEB_TOOLS = "10.5.2"  # https://github.com/esphome/esp-web-tools
PACK_OFFSET = 0x350000  # the "assets" partition, partitions.csv
NVS = (0x9000, 0xE000)  # never written: the board's settings, partitions.csv


def tracked_text():
    files = subprocess.run(["git", "ls-files", "-z"], cwd=ROOT, capture_output=True, check=True).stdout.split(b"\0")
    return b"\n".join((ROOT / f.decode()).read_bytes() for f in files if f and (ROOT / f.decode()).is_file())


def secrets():
    """(define name, string) for every string literal in src/secrets.h, and in every profile's
    secrets.h when it's linked in from the private repo (tools/profile.py)."""
    path = ROOT / "src" / "secrets.h"
    if not path.exists():
        return []
    paths = [path.resolve()]
    if paths[0].parent.parent.name == "profiles":
        paths = sorted(paths[0].parent.parent.glob("*/secrets.h"))
    out, name = [], None
    for line in (l for p in paths for l in p.read_text().splitlines()):
        m = re.match(r"\s*#\s*define\s+(\w+)", line)
        if m:
            name = m.group(1)
        if name:
            for tok in re.findall(r'"(?:[^"\\]|\\.)*"|//.*', line):  # strings, up to a comment
                if tok.startswith("//"):
                    break
                out.append((name, tok[1:-1].encode().decode("unicode_escape").encode("latin-1", "replace")))
        if not line.rstrip().endswith("\\"):  # a define goes on past a line ending in a backslash
            name = None
    return out


def leaks(blobs):
    """What personal text turns up in the files to publish."""
    found = []
    public = tracked_text()
    for name, value in secrets():
        if name == "OTA_PUBKEY":  # a public key, carried by the site build on purpose
            continue
        if len(value.strip()) >= 4 and value not in public and any(value in b for b in blobs.values()):
            found.append(f"src/secrets.h {name}")
    letters = ROOT / "letters" / "letters.txt"
    if letters.exists():
        for i, line in enumerate(letters.read_text().splitlines(), 1):
            text = line.strip()
            if len(text) >= 16 and not text.startswith("#"):
                probe = text[:24].encode("cp437", "replace")
                if probe not in public and any(probe in b for b in blobs.values()):
                    found.append(f"letters/letters.txt line {i}")
    names = lambda p: {l.split("\t")[0] for l in p.read_text().splitlines() if l} if p.exists() else set()
    for pal in sorted(names(PACK.with_name("private.names")) - names(PACK.with_name("public.names"))):
        if len(pal) >= 4 and any(pal.encode() in b for b in blobs.values()):
            found.append(f"the private pal {pal!r}")
    return found


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--repo", default="", help="the public repository's address, for the page's source link")
    ap.add_argument("--ota", action="store_true", help="the site build (pio run -e site), with signed updates")
    a = ap.parse_args()
    BUILD = ROOT / ".pio" / "build" / ("site" if a.ota else "public")

    app = BUILD / "firmware.bin"
    for p in (app, BUILD / "bootloader.bin", BUILD / "partitions.bin", PACK, BOOT_APP0):
        if not p.exists():
            sys.exit(f"Missing {p}. Build first: pio run -e {BUILD.name}")
    if PACK.stat().st_mtime > app.stat().st_mtime + 5:
        sys.exit(f"{PACK} is newer than the app. Build again: pio run -e {BUILD.name}")
    m = re.search(rb"(\d+\.\d+\.\d+) \((\d{10})\)", app.read_bytes())
    if not m:
        sys.exit(f"No version string in {app}.")
    version, build = m.group(1).decode(), m.group(2).decode()

    if OUT.exists():
        shutil.rmtree(OUT)
    (OUT / "firmware").mkdir(parents=True)
    boot = (BUILD / "bootloader.bin").read_bytes()
    if boot[:4] != bytes([0xE9, 0x03, 0x02, 0x20]):  # an image, 3 segments; DIO; 4 MB at 40 MHz
        sys.exit(f"The bootloader's header isn't DIO, 40 MHz, 4 MB: {boot[:4].hex()}")
    parts = []
    for offset, src, name in ((0x1000, BUILD / "bootloader.bin", "bootloader.bin"),
                              (0x8000, BUILD / "partitions.bin", "partitions.bin"),
                              (0xE000, BOOT_APP0, "boot_app0.bin"),
                              (0x10000, app, f"desk-pal-{build}.bin"),
                              (PACK_OFFSET, PACK, f"pack-{hashlib.sha256(PACK.read_bytes()).hexdigest()[:12]}.bin")):
        end = offset + src.stat().st_size
        if offset < NVS[1] and end > NVS[0]:
            sys.exit(f"{name} would overwrite the board's settings (0x{offset:x}-0x{end:x})")
        shutil.copyfile(src, OUT / "firmware" / name)
        parts.append({"path": f"firmware/{name}", "offset": offset})

    manifest = {
        "name": "Desk Pal",
        "version": f"{version} ({build})",
        "new_install_prompt_erase": True,  # a first install starts clean
        "new_install_improv_wait_time": 0,  # setup is on the phone page, not Improv
        "builds": [{"chipFamily": "ESP32", "parts": parts}],
    }
    (OUT / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")

    if a.ota:  # updates for boards flashed from here: OUT/<channel>/, as tools/ota_publish.py stages them
        site = (ROOT / "src" / "site_ota.h").read_text()
        channel = re.search(r'#define OTA_CHANNEL "([a-z0-9-]+)"', site).group(1)
        url = re.search(r'#define OTA_URL "([^"]+)"', site).group(1)
        sys.path.insert(0, str(ROOT / "tools"))
        import ota_publish
        ota_publish.stage(channel, "site", str(OUT), force=False)
        print(f"Boards flashed from this site check {url.rstrip('/')}/{channel}/manifest.json once a night.")

    shots = sorted(p for p in (ROOT / "docs" / "media").glob("*.png"))
    (OUT / "media").mkdir()
    for p in shots:
        shutil.copyfile(p, OUT / "media" / p.name)
    gallery = "\n".join(f'      <img src="media/{p.name}" alt="{p.stem.replace("-", " ")}" width="320" height="240" loading="lazy">'
                        for p in shots)
    page = (ROOT / "web" / "index.html").read_text()
    for key, value in {"VERSION": f"{version} ({build})", "ESP_WEB_TOOLS": ESP_WEB_TOOLS, "GALLERY": gallery,
                       "SOURCE": f'<a href="{a.repo}">Source code</a> &middot; ' if a.repo else ""}.items():
        assert "{{" + key + "}}" in page, f"web/index.html lost its {{{{{key}}}}} marker"
        page = page.replace("{{" + key + "}}", value)
    (OUT / "index.html").write_text(page)
    rules = "/firmware/*\n  Cache-Control: public, max-age=31536000, immutable\n"
    if a.ota:  # app and pack names change with their contents; the manifest is checked fresh each time
        rules += "".join(f"/{channel}/{k}-*\n  Cache-Control: public, max-age=31536000, immutable\n" for k in ("app", "pack"))
        rules += f"/{channel}/manifest.*\n  Cache-Control: no-cache\n"
    (OUT / "_headers").write_text(rules)

    blobs = {p.name: p.read_bytes() for p in OUT.rglob("*") if p.is_file() and p.suffix != ".png"}
    blobs["firmware.bin"] = app.read_bytes()
    found = leaks(blobs)
    if found:
        shutil.rmtree(OUT)
        sys.exit("Personal data in the public build, nothing written:\n  " + "\n  ".join(found))
    size = sum(p.stat().st_size for p in OUT.rglob("*") if p.is_file())
    print(f"Web flasher for {version} ({build}) in {OUT}, {size // 1024} KB. Checked: no secrets, letters or private pals.")
    print(f"Try it: python3 -m http.server -d {OUT.relative_to(ROOT)} 8000, then http://localhost:8000 in Chrome or Edge.")


if __name__ == "__main__":
    main()
