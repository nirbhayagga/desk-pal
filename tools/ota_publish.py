"""Signs a build for over-the-air updates and publishes it with the update server (ota/README.md).

  python3 -I -B tools/ota_publish.py keygen
      Makes the signing key, ~/.config/cyd-gift/ota_key.pem (keep it safe, never commit it),
      and prints the public half for OTA_PUBKEY in src/secrets.h.

  python3 -I -B tools/ota_publish.py stage CHANNEL [--env app|site] [--out DIR] [--deploy] [--force]
      After `pio run -e ENV`: copies the app and the art pack to DIR/CHANNEL/ (default
      ota/builds/CHANNEL/, the server's files), writes manifest.json and signs it (manifest.sig).
      --deploy then runs `deploy`. Refuses a build without an update key, and an app build
      without a built-in OTA_URL and OTA_TOKEN (a board using the built-in ones would lose them),
      unless --force. tools/make_web.py --ota stages the site build (env:site) this way too.

  python3 -I -B tools/ota_publish.py release [PROFILE ...] [--deploy]
      Every board's update in one go: for each profile in the private repo (tools/profile.py; all
      of them unless some are named) it links the profile, runs `pio run -e app` and stages the
      build to the channel that profile's secrets.h names (OTA_CHANNEL), so each board gets a
      build with its own settings and board type (BOARD_E32). Skips a profile without OTA_URL,
      OTA_TOKEN or OTA_CHANNEL, and links the profile that was in use back at the end. --deploy
      then runs `deploy`. A profile whose secrets.h also has DESK_OTA_CHANNEL and DESK_OTA_TOKEN
      gets its personal Windows app built too (in a podman container, build/win-PROFILE/) and
      staged to that channel, so the app updates itself along with the boards
      (desktop/selfupdate.h). --no-app leaves the app out.

  python3 -I -B tools/ota_publish.py stage-app CHANNEL EXE [--out DIR]
      Stages a personal Windows app (desk-pal.exe) the same way: DIR/CHANNEL/ gets the exe, a
      manifest naming it and the signature.

  python3 -I -B tools/ota_publish.py tokens
      Sets the server's TOKENS secret from the profiles (each one's OTA_TOKEN and OTA_CHANNEL, and
      DESK_OTA_TOKEN and DESK_OTA_CHANNEL for its Windows app), through
      `npx wrangler secret put`, without showing them. It replaces the whole secret: a token that isn't
      in a profile stops working.

  python3 -I -B tools/ota_publish.py deploy [--url URL]
      Runs `npx wrangler deploy` in ota/, which uploads the Worker together with everything in
      ota/builds/ (that folder is the server's whole content: a channel missing from it is gone
      from the server too), then runs `check`.

  python3 -I -B tools/ota_publish.py check URL
      Asks the server for each staged channel's manifest with no token and with a wrong one, and
      fails unless both are refused (401). A 200 means the files are public: check
      run_worker_first in ota/wrangler.toml.

Needs openssl. Boards only install a build newer than their own, from their own channel, signed
with the key whose public half they were built with.
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
KEY_DIR = Path.home() / ".config" / "cyd-gift"
KEY = KEY_DIR / "ota_key.pem"
PUB = KEY_DIR / "ota_key.pub.pem"
OTA = ROOT / "ota"
BUILDS = OTA / "builds"  # [assets] directory in ota/wrangler.toml
SECRETS = ROOT / "src" / "secrets.h"
PRIVATE = Path(os.environ.get("CYD_PRIVATE") or ROOT.parent / "cyd-gift-private").resolve()  # as in tools/profile.py


def run(*cmd, **kw):
    return subprocess.run(cmd, check=True, **kw)


def secret(name, path=SECRETS):
    """A string #define from src/secrets.h (or another secrets.h), or "" (never printed)."""
    if not path.exists():
        return ""
    m = re.search(rf'^\s*#define\s+{name}\s+"([^"]*)"', path.read_text(), re.M)
    return m.group(1) if m else ""


def linked_profile():
    """The profile tools/profile.py linked in, from where src/secrets.h points."""
    if not SECRETS.is_symlink():
        return None
    parts = Path(os.readlink(SECRETS)).parts
    return parts[parts.index("profiles") + 1] if "profiles" in parts[:-1] else None


WIN_IMAGE = "localhost/desk-pal-win"
WIN_FILE = """FROM registry.fedoraproject.org/fedora:43
RUN dnf install -y mingw64-gcc-c++ mingw64-zlib-static mingw64-winpthreads-static cmake make python3 && dnf clean all
"""


def build_win(name):
    """The linked profile's personal Windows app, cross-compiled in a container. Returns the exe."""
    if not shutil.which("podman"):
        sys.exit("No podman on this computer: the Windows app can't be built here (--no-app leaves it out).")
    if subprocess.run(["podman", "image", "exists", WIN_IMAGE]).returncode:
        print("  making the build container (once)...")
        run("podman", "build", "-q", "-t", WIN_IMAGE, "-", input=WIN_FILE, text=True, stdout=subprocess.DEVNULL)
    out = f"build/win-{name}"
    log = ROOT / "build" / f"win-{name}.log"
    log.parent.mkdir(exist_ok=True)
    with open(log, "w") as f:  # the private repo sits where the profile's links point from /src
        built = subprocess.run(
            ["podman", "run", "--rm", "--security-opt", "label=disable", "-v", f"{ROOT}:/src", "-v", f"{PRIVATE}:/{PRIVATE.name}",
             "-w", "/src", WIN_IMAGE, "bash", "-c",
             f"mingw64-cmake -S desktop -B {out} -DDESK_FETCH_SDL=ON -DDESK_PERSONAL=ON && cmake --build {out} -j"],
            stdout=f, stderr=subprocess.STDOUT)
    if built.returncode:
        sys.exit(f"The Windows app for {name} failed to build: see {log}")
    return ROOT / out / "desk-pal.exe"


def release(names, deploy_after, with_app=True):
    folder = PRIVATE / "profiles"
    every = sorted(p.name for p in folder.iterdir() if (p / "secrets.h").exists()) if folder.is_dir() else []
    for n in names:
        if n not in every:
            sys.exit(f"No profile {n!r} in {folder} (there are: {', '.join(every) or 'none'}).")
    todo = []
    for n in names or every:
        s = folder / n / "secrets.h"
        missing = [k for k in ("OTA_URL", "OTA_TOKEN", "OTA_CHANNEL") if not secret(k, s)]
        if missing:
            print(f"Skipping {n}: no {', '.join(missing)} in its secrets.h.")
        else:
            todo.append((n, secret("OTA_CHANNEL", s)))
    if not todo:
        sys.exit("Nothing to release.")
    apps = {n: secret("DESK_OTA_CHANNEL", folder / n / "secrets.h") for n, _ in todo
            if with_app and secret("DESK_OTA_CHANNEL", folder / n / "secrets.h") and secret("DESK_OTA_TOKEN", folder / n / "secrets.h")}
    channels = [c for _, c in todo] + list(apps.values())
    if len(set(channels)) != len(channels):
        sys.exit(f"Two profiles share a channel ({', '.join(channels)}): each board needs its own.")
    pio = shutil.which("pio") or str(Path.home() / ".platformio" / "penv" / "bin" / "pio")
    if not Path(pio).exists():
        sys.exit("No pio (PlatformIO) on this computer.")
    profile = [sys.executable, "-I", "-B", str(ROOT / "tools" / "profile.py")]
    before = linked_profile()
    try:
        for n, channel in todo:
            print(f"== {n} (channel {channel})")
            run(*profile, "use", n, cwd=ROOT, stdout=subprocess.DEVNULL)
            if linked_profile() != n:
                sys.exit(f"tools/profile.py couldn't link {n}: run it by hand to see why.")
            built = subprocess.run([pio, "run", "-e", "app"], cwd=ROOT, capture_output=True, text=True)
            if built.returncode:
                print("\n".join((built.stdout + built.stderr).splitlines()[-30:]))
                sys.exit(f"The build for {n} failed.")
            stage(channel, "app", None, False)
            if n in apps:
                print(f"== {n}'s Windows app (channel {apps[n]})")
                stage_app(apps[n], build_win(n), None)
    finally:
        if before and linked_profile() != before:
            subprocess.run([*profile, "use", before], cwd=ROOT, stdout=subprocess.DEVNULL)
            print(f"Linked {before} back in.")
    if deploy_after:
        deploy(None)


def tokens():
    out = {}
    for s in sorted((PRIVATE / "profiles").glob("*/secrets.h")):
        for pre in ("", "DESK_"):  # the board's, and its Windows app's
            token, channel = secret(pre + "OTA_TOKEN", s), secret(pre + "OTA_CHANNEL", s)
            if token and channel:
                if token in out:
                    sys.exit("Two tokens are the same: each board and each app needs its own.")
                out[token] = channel
    if not out:
        sys.exit("No profile has an OTA_TOKEN and an OTA_CHANNEL.")
    print(f"Setting TOKENS for: {', '.join(sorted(out.values()))}")
    r = subprocess.run(["npx", "wrangler", "secret", "put", "TOKENS"], cwd=OTA, input=json.dumps(out), text=True)
    if r.returncode:
        sys.exit("wrangler secret put failed.")


def keygen():
    if KEY.exists():
        sys.exit(f"{KEY} already exists. Boards built with its public half only take builds it signs; "
                 "move it away first if you really mean to start over.")
    KEY_DIR.mkdir(parents=True, exist_ok=True)
    os.chmod(KEY_DIR, 0o700)
    old = os.umask(0o077)
    try:
        run("openssl", "genpkey", "-algorithm", "EC", "-pkeyopt", "ec_paramgen_curve:P-256", "-out", str(KEY))
    finally:
        os.umask(old)
    run("openssl", "pkey", "-in", str(KEY), "-pubout", "-out", str(PUB))
    pem = PUB.read_text().strip()
    print(f"Signing key: {KEY} (private: back it up somewhere safe, never commit it)")
    print(f"Public key:  {PUB}\n\nFor src/secrets.h:\n")
    print('#define OTA_PUBKEY \\\n' + " \\\n".join(f'  "{line}\\n"' for line in pem.splitlines()))


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def stage(channel, env, out, force):
    if not re.fullmatch(r"[a-z0-9-]{1,32}", channel):
        sys.exit("A channel is 1-32 lowercase letters, digits or dashes.")
    if not KEY.exists():
        sys.exit(f"No signing key at {KEY}. Run: python3 -I -B tools/ota_publish.py keygen")
    app = ROOT / ".pio" / "build" / env / "firmware.bin"
    if not app.exists():
        sys.exit(f"No {app}. Build first: pio run -e {env}")
    blob = app.read_bytes()
    m = re.search(rb"(\d+\.\d+\.\d+) \((\d{10})\)", blob)
    if not m:
        sys.exit(f"No version string in {app}.")
    version, build = m.group(0).decode(), int(m.group(2))
    private = env == "app" and (ROOT / "tools" / "mine").exists()  # site and public use the public pack
    pack = ROOT / ".pio" / "packs" / ("private.bin" if private else "public.bin")
    if not pack.exists() or pack.stat().st_mtime > app.stat().st_mtime + 5:
        sys.exit(f"{pack} is missing or newer than the app. Build again: pio run -e {env}")

    # Settings equal to the built-in default aren't saved on the board (settings.cpp), so a board
    # using the built-in server address and token would lose them by installing a build without.
    if b"BEGIN PUBLIC KEY" not in blob and not force:
        sys.exit("This build has no update key (OTA_PUBKEY), so a board that installs it can't take another update.")
    if env == "app" and not force:
        missing = [n for n in ("OTA_URL", "OTA_TOKEN") if not secret(n) or secret(n).encode() not in blob]
        if missing:
            sys.exit(f"This build has no built-in {' or '.join(missing)}. A board that uses the built-in "
                     "ones would lose them by installing it and stop updating. Add them to src/secrets.h "
                     "and build again, or pass --force if every board has its own set on the phone page.")

    write_channel(channel, out, {"channel": channel, "build": build, "version": version},
                  {"app": (app, f"app-{build}.bin"), "pack": (pack, f"pack-{sha(pack)[:12]}.bin")})


def stage_app(channel, exe, out):
    """A personal Windows app for its own channel (desktop/selfupdate.h)."""
    exe = Path(exe)
    if not re.fullmatch(r"[a-z0-9-]{1,32}", channel):
        sys.exit("A channel is 1-32 lowercase letters, digits or dashes.")
    if not KEY.exists():
        sys.exit(f"No signing key at {KEY}. Run: python3 -I -B tools/ota_publish.py keygen")
    if not exe.exists():
        sys.exit(f"No {exe}.")
    blob = exe.read_bytes()
    m = re.search(rb"desk-build (\d{10})\x00", blob)
    if not m or channel.encode() + b"\x00" not in blob or b"BEGIN PUBLIC KEY" not in blob:
        sys.exit(f"{exe} wasn't built to update itself from channel {channel!r}: its profile's secrets.h needs "
                 "DESK_OTA_CHANNEL and DESK_OTA_TOKEN (and OTA_URL and OTA_PUBKEY), and the build needs -DDESK_PERSONAL=ON.")
    build = int(m.group(1))
    version = f"{(ROOT / 'VERSION').read_text().strip()} ({build})"
    write_channel(channel, out, {"channel": channel, "build": build, "version": version}, {"exe": (exe, f"desk-pal-{build}.exe")})


def write_channel(channel, out, manifest, files):
    folder = (Path(out) if out else BUILDS) / channel
    if folder.exists():
        shutil.rmtree(folder)
    folder.mkdir(parents=True)
    for part, (src, name) in files.items():
        shutil.copyfile(src, folder / name)
        manifest[part] = {"file": name, "size": src.stat().st_size, "sha256": sha(src)}
    body = json.dumps(manifest, separators=(",", ":")).encode()
    (folder / "manifest.json").write_bytes(body)
    der = run("openssl", "dgst", "-sha256", "-sign", str(KEY), str(folder / "manifest.json"), capture_output=True).stdout
    (folder / "manifest.sig").write_text(der.hex() + "\n")
    if PUB.exists():  # the check the board does
        sig = KEY_DIR / ".sig.der"
        sig.write_bytes(der)
        try:
            run("openssl", "dgst", "-sha256", "-verify", str(PUB), "-signature", str(sig), str(folder / "manifest.json"),
                capture_output=True)
        finally:
            sig.unlink()
    print(f"Staged {manifest['version']} for channel {channel!r} in {folder}:")
    for name in sorted(p.name for p in folder.iterdir()):
        print(f"  {name}  {(folder / name).stat().st_size} bytes")


def status(url, token=None):
    req = urllib.request.Request(url, method="GET", headers={"User-Agent": "cyd-ota-check"})
    if token:
        req.add_header("Authorization", f"Bearer {token}")
    try:
        with urllib.request.urlopen(req, timeout=20) as r:
            return r.status
    except urllib.error.HTTPError as e:
        return e.code
    except urllib.error.URLError:
        return None


def check(url):
    url = url.rstrip("/")
    channels = sorted(p.name for p in BUILDS.iterdir() if (p / "manifest.json").exists()) if BUILDS.exists() else []
    probes = channels or ["check"]  # nothing staged yet: at least see that the Worker answers
    bad = []
    for ch in probes:
        target = f"{url}/{ch}/manifest.json"
        for label, token in (("no token", None), ("a wrong token", "not-a-real-token")):
            for attempt in range(5):  # a fresh deploy can take a few seconds to answer everywhere
                code = status(target, token)
                if code in (200, 401):
                    break
                time.sleep(3)
            print(f"  /{ch}/manifest.json with {label}: {code}")
            if code != 401:
                bad.append((ch, label, code))
    if any(code == 200 for _, _, code in bad):
        sys.exit("\nTHE BUILDS ARE PUBLIC: the server handed a manifest to a request without a valid token. "
                 "Check run_worker_first = true under [assets] in ota/wrangler.toml and deploy again.")
    if bad:
        sys.exit("\nThe server didn't answer as expected (should be 401). Check the address and the deploy.")
    print("OK: nothing is served without a valid token." if channels else
          "OK: the Worker answers and refuses requests without a token. Nothing is staged yet.")


def deploy(url):
    BUILDS.mkdir(exist_ok=True)
    if not any(BUILDS.rglob("manifest.json")):
        print("Nothing staged in ota/builds/: deploying the Worker with no builds.")
    r = subprocess.run(["npx", "wrangler", "deploy"], cwd=OTA, stdout=subprocess.PIPE, text=True)
    sys.stdout.write(r.stdout)
    if r.returncode:
        sys.exit("wrangler deploy failed.")
    found = re.search(r"https://[\w.-]+\.workers\.dev", r.stdout)
    url = url or (found.group(0) if found else secret("OTA_URL"))
    if not url:
        sys.exit("Deployed, but couldn't tell the server's address. Run: python3 -I -B tools/ota_publish.py check URL")
    print(f"\nChecking that {url} serves nothing without a token:")
    check(url)
    print("Boards pick up new builds after 3 AM, or press Check for updates on the phone page.")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("keygen")
    sub.add_parser("tokens")
    st = sub.add_parser("stage")
    st.add_argument("channel")
    st.add_argument("--env", default="app", choices=["app", "site"])
    st.add_argument("--out")
    st.add_argument("--deploy", action="store_true")
    st.add_argument("--force", action="store_true")
    rl = sub.add_parser("release")
    rl.add_argument("profiles", nargs="*")
    rl.add_argument("--deploy", action="store_true")
    rl.add_argument("--no-app", action="store_true")
    sa = sub.add_parser("stage-app")
    sa.add_argument("channel")
    sa.add_argument("exe")
    sa.add_argument("--out")
    dp = sub.add_parser("deploy")
    dp.add_argument("--url")
    ck = sub.add_parser("check")
    ck.add_argument("url")
    a = ap.parse_args()
    if a.cmd == "keygen":
        keygen()
    elif a.cmd == "tokens":
        tokens()
    elif a.cmd == "stage":
        stage(a.channel, a.env, a.out, a.force)
        if a.deploy:
            if a.out:
                sys.exit("--deploy publishes ota/builds/, so it can't go with --out.")
            deploy(None)
    elif a.cmd == "release":
        release(a.profiles, a.deploy, not a.no_app)
    elif a.cmd == "stage-app":
        stage_app(a.channel, a.exe, a.out)
    elif a.cmd == "deploy":
        deploy(a.url)
    else:
        check(a.url)


if __name__ == "__main__":
    main()
