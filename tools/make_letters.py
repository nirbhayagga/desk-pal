#!/usr/bin/env python3
"""Turn the letters you write into firmware data. The pet brings each one on its day.

    python3 -I -B tools/make_letters.py            # letters/letters.txt -> src/letters_data.h
    python3 -I -B tools/make_letters.py --plan 5   # a letters.txt outline for the next 5 years of occasions
    python3 -I -B tools/make_letters.py --public   # occasions.txt only, nothing personal (the web flasher)

The build runs the first form on its own (tools/pio_letters.py), so after editing letters.txt
just build and upload. Every build gets letters/occasions.txt (the pets' own letters for the
holidays, her birthday and the anniversary, five years of them). letters/letters.txt is yours
and private (in .gitignore): its letters go in as well, and on a day that has both, yours comes
first and the pets' after it. letters/example.txt is a sample to copy.

letters.txt looks like this:

    # Lines starting with # are notes to yourself.
    === 2027-02-14 08:00 | Happy Valentine's Day!
    The letter itself. Lines wrap on the screen by themselves,
    and a blank line starts a new paragraph.

    <3 draws a little heart.
    === 2027-03-17 | Happy anniversary!
    Without a time, it comes when she's up (wake-up time in Settings).
    === first | Welcome home!
    "first" means her first day with it, whenever that is.
    === birthday 2027 | Happy birthday!
    "birthday", "anniversary" and "thanksgiving" with a year stand for that year's date
    (BIRTHDAY and TOGETHER_SINCE in src/secrets.h; skipped when those are empty). {years}
    becomes how many years together.

Letters with nothing written under the heading are left out, so the --plan outline can stay
half filled in. The screen's font has plain English letters plus the accented ones Spanish
uses; curly quotes and dashes are straightened, and anything else (emoji) is dropped with a
warning.
"""
import datetime
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MINE, OCCASIONS = ROOT / "letters" / "letters.txt", ROOT / "letters" / "occasions.txt"


def pet_names():
    """The pets' default names ("Snowball, Pepper ... and Fuzz"): the ones that live on this board,
    from PETS_HOME in secrets.h (names or groups; empty: all of them) and the pack's list of
    pets (--pets FILE, "name<TAB>group" lines written with the pack)."""
    want = {n.strip().lower() for n in secrets()("PETS_HOME").split(",") if n.strip()}
    path = sys.argv[sys.argv.index("--pets") + 1] if "--pets" in sys.argv else ""
    rows = [ln.split("\t") + [""] for ln in Path(path).read_text().split("\n") if ln] if path and Path(path).exists() else []
    nicks = [r[0] for r in rows if not want or r[0].lower() in want or r[1].lower() in want]
    if not nicks:
        return "a whole bunch of us"
    return ", ".join(nicks[:-1]) + " and " + nicks[-1] if len(nicks) > 1 else nicks[0]
OUT = Path(sys.argv[sys.argv.index("--out") + 1]) if "--out" in sys.argv else ROOT / "src" / "letters_data.h"

# Code page 437, the screen font's character set, for the accented letters.
CP437 = {"á": 0xA0, "é": 0x82, "í": 0xA1, "ó": 0xA2, "ú": 0xA3, "ñ": 0xA4, "Ñ": 0xA5, "ü": 0x81, "Ü": 0x9A,
         "¿": 0xA8, "¡": 0xAD, "É": 0x90, "ä": 0x84, "ö": 0x94, "Ä": 0x8E, "Ö": 0x99, "ç": 0x87, "Ç": 0x80,
         "è": 0x8A, "ê": 0x88, "ë": 0x89, "à": 0x85, "â": 0x83, "å": 0x86, "ï": 0x8B, "î": 0x8C, "ì": 0x8D,
         "ô": 0x93, "ò": 0x95, "û": 0x96, "ù": 0x97, "ÿ": 0x98}
PLAIN = {"‘": "'", "’": "'", "“": '"', "”": '"', "–": "-", "—": " - ", "…": "...", " ": " ",
         "Á": "A", "Í": "I", "Ó": "O", "Ú": "U", "❤": "<3", "♥": "<3", "❤️": "<3"}


def screen_bytes(text, where):
    out = bytearray()
    for ch in text:
        ch = PLAIN.get(ch, ch)
        for c in ch:
            if 32 <= ord(c) < 127 or c == "\n":
                out.append(ord(c))
            elif c in CP437:
                out.append(CP437[c])
            elif c == "️":
                pass
            else:
                print(f"warning: {where}: the screen can't show {c!r}; left out", file=sys.stderr)
    return bytes(out)


def c_string(b):
    """A C literal; a new literal starts after each \\x escape so following letters aren't read as hex."""
    parts, cur = [], ""
    for v in b:
        if v == 10:
            cur += "\\n"
        elif v in (34, 92):
            cur += "\\" + chr(v)
        elif v < 128:
            cur += chr(v)
        else:
            parts.append(cur + f"\\x{v:02X}")
            cur = ""
    parts.append(cur)
    return " ".join(f'"{p}"' for p in parts)


HEAD = re.compile(r"^===\s*(?:(\d{4}-\d{2}-\d{2})|(birthday|anniversary|thanksgiving)\s+(\d{4}))"
                  r"(?:\s+(\d{1,2}):(\d{2}))?\s*\|\s*(.+?)\s*$")


def secrets():
    path = ROOT / "src" / "secrets.h"
    text = path.read_text() if path.exists() and not PUBLIC else ""
    return lambda k: (re.search(rf'#define\s+{k}\s+"([^"]*)"', text) or [None, ""])[1]


def on(year, month, day):  # Feb 29 falls on Feb 28 in other years
    try:
        return datetime.date(year, month, day)
    except ValueError:
        return datetime.date(year, month, day - 1)


def resolve(kind, year, get):
    """The date a named day falls on in a year, and the years together then; None to skip it."""
    if kind == "thanksgiving":  # the fourth Thursday of November
        first = datetime.date(year, 11, 1)
        return first + datetime.timedelta(days=(3 - first.weekday()) % 7 + 21), 0
    if kind == "birthday":
        b = get("BIRTHDAY")
        return (on(year, int(b[:2]), int(b[3:5])), 0) if re.fullmatch(r"\d{2}-\d{2}", b) else None
    since = get("TOGETHER_SINCE")
    if not re.fullmatch(r"\d{4}-\d{2}-\d{2}", since) or year <= int(since[:4]):
        return None
    return on(year, int(since[5:7]), int(since[8:10])), year - int(since[:4])


PUBLIC = "--public" in sys.argv


def parse(path):
    letters, cur, get = [], None, secrets()
    for n, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if line.startswith("#"):
            continue
        line = re.sub(r"^===\s*first\b", "=== 2000-01-01", line)  # the first day (letters.cpp FIRST_DAY)
        m = HEAD.match(line)
        if m:
            date, kind, year, hh, mm, title = m.groups()
            years = 0
            if kind:
                r = resolve(kind, int(year), get)
                date, years = (r[0].isoformat(), r[1]) if r else (None, 0)
            else:
                datetime.date.fromisoformat(date)  # a bad date stops the build here
            cur = {"date": date, "minute": int(hh) * 60 + int(mm) if hh else -1, "title": title,
                   "years": years, "lines": [], "where": f"{path.name}:{n}"}
            letters.append(cur)
        elif line.startswith("==="):
            sys.exit(f"{path.name}:{n}: a heading looks like '=== 2027-02-14 08:00 | Title'")
        elif cur is not None:
            cur["lines"].append(line.rstrip())
    out = []
    for L in letters:
        body = "\n".join(L["lines"]).strip("\n")
        body = re.sub(r"\n{3,}", "\n\n", body)
        if body.strip() and L["date"]:
            soda = (get("SODA") or "soda", get("SODA_CAP") or "Soda")
            pets = pet_names()
            fill = lambda t: (t.replace("{years}", str(L["years"])).replace("{soda}", soda[0]).replace("{Soda}", soda[1])
                              .replace("{pets}", pets))
            out.append({**L, "title": fill(L["title"]), "body": fill(body)})
    return sorted(out, key=lambda L: (L["date"], L["minute"]))


def build():
    mine = parse(MINE) if MINE.exists() and not PUBLIC else []
    pets = parse(OCCASIONS)
    # On the same day the later one in the list is brought over first: yours, then the pets'.
    letters = sorted(pets + mine, key=lambda L: (L["date"], L["minute"]))
    rows = []
    for L in letters:
        title = screen_bytes(L["title"], L["where"])
        body = screen_bytes(L["body"], L["where"])
        rows.append(f'  {{"{L["date"]}", {L["minute"]}, {c_string(title)},\n   {c_string(body)}}},')
    text = "\n".join([
        "// Generated by tools/make_letters.py from letters/occasions.txt and letters.txt. Do not edit.",
        "#pragma once", "#include <stdint.h>", "",
        "// date, minute of the day it arrives (-1: when she's up), title, body",
        "struct LetterData { const char *date; int16_t minute; const char *title, *body; };",
        "static const LetterData LETTERS[] = {",
        *(rows or ['  {"", -1, "", ""},']),
        "};",
        f"static const int LETTER_COUNT = {len(letters)};", ""])
    if not OUT.exists() or OUT.read_text() != text:
        OUT.write_text(text)
    print(f"letters: {len(pets)} from occasions.txt, {len(mine)} from letters.txt")


def plan(years):
    get = secrets()
    since, bday = get("TOGETHER_SINCE"), get("BIRTHDAY")
    today = datetime.date.today()
    days = []
    for y in range(today.year, today.year + years + 1):
        days.append((f"{y}-01-01", "Happy New Year!"))
        days.append((f"{y}-02-14", "Happy Valentine's Day!"))
        if since:
            sy = int(since[:4])
            days.append((f"{y}{since[4:]}", f"Happy {y - sy} year anniversary!" if y > sy else "Happy anniversary!"))
        if bday:
            days.append((f"{y}-{bday}", "Happy birthday!"))
        days.append((f"{y}-12-25", "Merry Christmas!"))
    print("# Write each letter under its heading; empty ones are skipped. Add a time after the date")
    print("# (=== 2027-02-14 08:00 | ...) to pick when it arrives; without one it comes when she's up.")
    print("# On a day that has a letter in occasions.txt too, yours comes first and the pets' after it.\n")
    for d, title in sorted(days):
        if d >= today.isoformat():
            print(f"=== {d} | {title}\n")


if __name__ == "__main__":
    if len(sys.argv) > 2 and sys.argv[1] == "--plan" and not PUBLIC:
        plan(int(sys.argv[2]))
    else:
        build()
