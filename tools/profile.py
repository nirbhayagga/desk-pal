"""Links in your private files from a separate private repo, one profile per board.

The files this repo never commits (src/secrets.h, src/mine/, tools/mine/, letters/letters.txt)
live in a private repo, by default ../cyd-gift-private next to this one (or $CYD_PRIVATE):

    profiles/<name>/secrets.h    one per board: her name, dates, pets, update channel...
    profiles/<name>/letters.txt  the letters for that board, if you write any
    src/mine/  tools/mine/       your own art and pals, shared by every profile

Here they're symbolic links into it, so backing them up is committing and pushing that repo.

    python3 -I -B tools/profile.py            # which profile is in use, and the links
    python3 -I -B tools/profile.py use gift   # build for the board whose profile is "gift"

It never replaces a real file or folder with a link unless the private repo has the same thing,
so nothing you changed here is lost: copy it over there first.
"""
import filecmp
import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PRIVATE = Path(os.environ.get("CYD_PRIVATE") or ROOT.parent / "cyd-gift-private").resolve()
SHARED = ["src/mine", "tools/mine"]  # the same path in both repos
LETTERS = "letters/letters.txt"  # from the profile: letters are for one person


def same(a: Path, b: Path):
    if a.is_dir() and b.is_dir():
        c = filecmp.dircmp(a, b)
        return not (c.left_only or c.right_only or c.diff_files or c.funny_files) and all(
            same(a / d, b / d) for d in c.common_dirs)
    return a.is_file() and b.is_file() and filecmp.cmp(a, b, shallow=False)


def link(here: Path, there: Path):
    """Make here a relative link to there; False if a different real file is in the way."""
    if here.is_symlink():
        here.unlink()
    elif here.exists():
        if not same(here, there):
            print(f"  {here.relative_to(ROOT)} differs from {there}: copy it over there first, then run this again")
            return False
        if here.is_dir():
            for p in sorted(here.rglob("*"), reverse=True):
                p.rmdir() if p.is_dir() else p.unlink()
            here.rmdir()
        else:
            here.unlink()
    here.symlink_to(os.path.relpath(there, here.parent))
    return True


def show():
    print(f"Private repo: {PRIVATE}{'' if PRIVATE.is_dir() else ' (missing)'}")
    s = ROOT / "src" / "secrets.h"
    if s.is_symlink():
        target = s.resolve()
        name = target.parent.name if target.parent.parent.name == "profiles" else "?"
        print(f"Profile: {name}{'' if target.exists() else ' (its secrets.h is missing)'}")
    else:
        print("Profile: none linked" + (" (src/secrets.h is a plain file)" if s.exists() else ""))
    if (PRIVATE / "profiles").is_dir():
        print("Profiles: " + ", ".join(sorted(p.name for p in (PRIVATE / "profiles").iterdir() if (p / "secrets.h").exists())))
    for rel in SHARED + [LETTERS]:
        p = ROOT / rel
        state = "linked" if p.is_symlink() and p.exists() else "broken link" if p.is_symlink() else "plain" if p.exists() else "none"
        print(f"  {rel}: {state}")


def use(name):
    prof = PRIVATE / "profiles" / name / "secrets.h"
    if not prof.exists():
        sys.exit(f"No profile {name!r}: {prof} is missing.")
    ok = link(ROOT / "src" / "secrets.h", prof)
    os.utime(prof)  # the build compares times first: two profiles saved in the same second look like one file
    for rel, there in [(r, PRIVATE / r) for r in SHARED] + [(LETTERS, prof.parent / "letters.txt")]:
        if there.exists():
            ok = link(ROOT / rel, there) and ok
        elif (ROOT / rel).is_symlink():
            (ROOT / rel).unlink()  # this profile has none, or the private repo dropped it
    show()
    if not ok:
        sys.exit(1)


if __name__ == "__main__":
    a = sys.argv[1:]
    if a[:1] == ["use"] and len(a) == 2:
        use(a[1])
    elif not a:
        show()
    else:
        sys.exit(__doc__)
