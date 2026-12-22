#!/usr/bin/env python3
"""A multiplayer mode (docs/MULTIPLAYER_MODES.md) without the game: its files are looked over, then its scripts and the real API run in up to
eight made-up games that play it together: invitation, start, falling, leaving, joining late, the referee going, the end, everything given back.

    python3 tools/mode_check.py                        all modes in modes/, the template too
    python3 tools/mode_check.py modes/capture-the-flag one; any folder, also one in your mods folder

A tests.lua in the mode's folder runs after that (modes/capture-the-flag/tests.lua shows how). Needs Python and a C++ compiler, not the game. It
takes seconds. Exits non-zero when something is wrong, and says what.
"""
import os
import re
import sys
import zlib
from argparse import ArgumentParser, RawDescriptionHelpFormatter
from glob import glob
from subprocess import call, run

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import headless  # noqa: E402

MODES = os.path.join(headless.ROOT, "modes")
LIB = os.path.join(MODES, "lib")
LANGUAGES = sorted(os.path.basename(p)[6:-4] for p in glob(os.path.join(LIB, "words_*.lua")))
# may be shipped inside a program under the GPL 3.0 or later
LICENCES = ("gpl-3.0-or-later", "gpl-3.0", "gpl-2.0-or-later", "lgpl-3.0-or-later", "lgpl-2.1-or-later", "mit", "isc", "bsd-2-clause", "bsd-3-clause", "apache-2.0", "0bsd", "zlib", "cc0-1.0", "unlicense")
# what a mode must not do itself, and what does it instead. The sandbox stops the rest (files elsewhere, programs, the network)
NOT_IN_A_MODE = (
    (r"\bgame\s*\.\s*_\w+|\bgame\s*\[", "game._...: the inside of the API; use the functions of docs/MODS.md"),
    (r"\b(load|loadstring|dofile|loadfile)\s*\(", "load(): the owner reads every script, so all of it has to be there as text"),
    (r"\bmultiplayer\s*\.\s*(channel|send|sendTo|on)\b", "messages of its own: use state, messages and mode.tell(), they are checked for you"),
    (r"\bmultiplayer\s*\.\s*(fight|revive|ghost|emptyStreets|watch|begin|done|setColour)\b", "the library does that (modes/lib/mode.lua)"),
    (r"\b(getmetatable|_G|_ENV)\b", "_G, _ENV: use local names"),
    (r"\b(GIVE_REMOTE_CONTROLLED|START_NEW_SCRIPT|LOAD_AND_LAUNCH|ACTIVATE_SAVE_MENU|DO_WEAPON_STUFF)\w*", "a game command that starts something outside of the mode"),
)


def read(path):
    with open(path, encoding="utf-8") as f:
        return f.read()


def pairs(path):
    return re.findall(r'^  \["((?:[^"\\]|\\.)*)"\] = "((?:[^"\\]|\\.)*)",$', read(path), re.M)


def without_comment(line):
    return re.match(r'(?:[^"-]|"(?:[^"\\]|\\.)*"|-(?!-))*', line).group(0)


def used_texts(scripts):
    """The texts marked with T"..." or K"..." in the scripts of a folder."""
    files = [p for p in glob(os.path.join(scripts, "**", "*.lua"), recursive=True) if not os.path.basename(p).startswith("words")]
    return {m for p in files for m in re.findall(r'\b[TK]\(?\s*"((?:[^"\\]|\\.)*)"', "\n".join(map(without_comment, read(p).split("\n"))))}


def word_faults(scripts, every_language=False, also=()):
    """What is wrong in the words_*.lua of a folder of scripts. every_language: a language that is not there is a fault too."""
    used = used_texts(scripts) | set(also)
    faults = []
    there = {os.path.basename(p)[6:-4]: p for p in glob(os.path.join(scripts, "words_*.lua"))}
    if every_language:
        faults += ["no words_%s.lua" % c for c in LANGUAGES if c not in there]
        menus = [os.path.basename(p)[:-5].replace("-", "_") for p in glob(os.path.join(headless.ROOT, "src", "ui", "lang", "*.lang"))]
        faults += ["no words_%s.lua for a language of the menus" % c for c in menus if c != "en" and c not in there]
    for code, path in sorted(there.items()):
        name, found = os.path.basename(path), pairs(path)
        words = dict(found)
        shared = set() if scripts == LIB or code not in LANGUAGES else set(dict(pairs(os.path.join(LIB, name))))
        lines = [line for line in read(path).split("\n") if line.lstrip().startswith('["')]
        faults += ["%s: not of the form   [\"English\"] = \"translation\",   %s" % (name, line.strip()) for line in lines if not re.match(r'^  \["(?:[^"\\]|\\.)*"\] = "(?:[^"\\]|\\.)*",$', line)]
        faults += ["%s: twice: %r" % (name, k) for k in words if [a for a, _ in found].count(k) > 1]
        faults += ["%s: missing: %r" % (name, k) for k in sorted(used - set(words) - shared)]
        faults += ["%s: not used: %r" % (name, k) for k in words if k not in used]
        faults += ["%s: %%s, %%d differ: %r -> %r" % (name, k, v) for k, v in found if re.findall("%.", k) != re.findall("%.", v) or not v]
    return faults


def ini_head(path):
    """The lines of mod.ini above the first [section]."""
    out = {}
    for line in read(path).splitlines():
        line = line.strip()
        if line.startswith("["):
            break
        if line and line[0] not in ";#" and "=" in line:
            k, v = line.split("=", 1)
            out[k.strip().lower()] = v.strip()
    return out


def checksum(scripts):
    """As modeSum() in src/game/sa_lua_modes.cpp."""
    files = sorted(os.path.relpath(p, scripts).replace(os.sep, "/") for p in glob(os.path.join(scripts, "**", "*.lua"), recursive=True))
    crc = 0
    for name in files:
        if not name.split("/")[-1].startswith("words_"):
            with open(os.path.join(scripts, name), "rb") as f:
                crc = zlib.crc32(f.read().replace(b"\r", b""), zlib.crc32((name + "\n").encode(), crc))
    return crc - (1 << 32) if crc >> 31 else crc


def files_faults(folder):
    """(faults, mod.ini as a dict, (least, most players))"""
    name, faults = os.path.basename(folder), []
    template = os.path.realpath(folder) == os.path.realpath(os.path.join(MODES, "template"))
    if not re.fullmatch(r"[a-z0-9][a-z0-9-]{1,40}", name):
        faults.append("the folder's name: small letters, figures and - only, such as king-of-the-hill")
    for need in ("mod.ini", "README.md", os.path.join("scripts", "main.lua")):
        if not os.path.isfile(os.path.join(folder, need)):
            faults.append("no " + need)
    if faults:
        return faults, {}, (2, 8)
    ini = ini_head(os.path.join(folder, "mod.ini"))
    faults += ["mod.ini: no line %s=" % k for k in ("name", "author", "version", "players", "description", "license") if not ini.get(k)]
    if ini.get("author") == "Your name" and not template:
        faults.append("mod.ini: author=Your name: put your name there")
    if ini.get("license") and ini["license"].lower() not in LICENCES:
        faults.append("mod.ini: license=%s: not one that can be shipped with a GPL-3.0 program (%s)" % (ini["license"], ", ".join(LICENCES)))
    m = re.fullmatch(r"(\d)(?:\s*-\s*(\d))?", ini.get("players", ""))
    players = (int(m.group(1)), int(m.group(2) or m.group(1))) if m else (2, 8)
    if ini.get("players") and not (m and 2 <= players[0] <= players[1] <= 8):
        faults.append("mod.ini: players=%s: from 2 to 8, such as players=2-8" % ini["players"])
    if "permissions" in ini or "native_any" in read(os.path.join(folder, "mod.ini")):
        faults.append("mod.ini: a mode needs no permissions")
    for path in sorted(glob(os.path.join(folder, "**", "*"), recursive=True)):
        rel = os.path.relpath(path, folder).replace(os.sep, "/")
        if os.path.isdir(path) or rel.startswith("save/") or rel == "settings.ini":
            continue
        if not rel.endswith((".lua", ".md", ".ini", ".txt")) and rel != "LICENSE":
            faults.append("%s: only scripts and texts, no pictures, sounds, models or programs" % rel)
        elif os.path.getsize(path) > 200000:
            faults.append("%s: over 200 KB" % rel)
        elif rel.startswith("scripts/") and rel.endswith(".lua"):
            for at, line in enumerate(read(path).splitlines(), 1):
                code = re.sub(r'"(?:[^"\\]|\\.)*"', '""', without_comment(line))
                faults += ["%s:%d: %s" % (rel, at, why) for what, why in NOT_IN_A_MODE if re.search(what, code)]
    scripts = os.path.join(folder, "scripts")
    ours = os.path.realpath(os.path.dirname(folder)) == os.path.realpath(MODES)
    shown = [ini[k] for k in ("name", "description") if ini.get(k)] # the Multiplayer page looks them up too
    faults += word_faults(scripts, every_language=ours and not template, also=shown)
    return faults, ini, players


def lua():
    """The program that runs the Lua files of tests/race_mod."""
    from lua_hud_check import lua_library
    return headless.build_test("race_mod_check", ["tests/race_mod/lua_main.cpp"], includes=["src", "third_party/lua"], libs=[lua_library()])


def program():
    """The same reading in the program itself (src/game/sa_lua_modes.cpp)."""
    return headless.build_test("modes_check", ["tests/modes/modes_check.cpp", "src/game/sa_lua_modes.cpp"], includes=["src"])


def check(folder, exe, reads):
    folder = os.path.abspath(folder)
    print("== %s" % os.path.basename(folder))
    faults, ini, players = files_faults(folder)
    print("\n".join("FAIL " + f for f in faults) or "ok   the files, mod.ini, the texts in all languages")
    if faults and not os.path.isfile(os.path.join(folder, "scripts", "main.lua")):
        return False
    own = "%d %d" % (checksum(os.path.join(folder, "scripts")), players[0])
    seen = run([reads, folder], capture_output=True, text=True).stdout.split()
    if seen[1:3] != own.split():
        faults.append("the program reads the folder differently: %s, here %s" % (" ".join(seen), own))
        print("FAIL " + faults[-1])
    about = "\n".join([folder.replace(os.sep, "/"), os.path.basename(folder), str(checksum(os.path.join(folder, "scripts"))), str(players[0]), str(players[1])])
    sys.stdout.flush()
    return call([exe, os.path.join(headless.ROOT, "tests", "race_mod", "mode_check.lua"), headless.ROOT, about]) == 0 and not faults


def main():
    ap = ArgumentParser(description=__doc__, formatter_class=RawDescriptionHelpFormatter)
    ap.add_argument("folder", nargs="*", help="the folder of a mode; without one: all of modes/")
    folders = ap.parse_args().folder
    ok = True
    if not folders:
        folders = [p for p in sorted(glob(os.path.join(MODES, "*"))) if os.path.isdir(p) and os.path.basename(p) != "lib"]
        faults = ["modes/lib: " + f for f in word_faults(LIB, every_language=True)]
        print("\n".join("FAIL " + f for f in faults) or "ok   the texts of modes/lib in all languages")
        ok = not faults
    exe, reads = lua(), program()
    ok = call([reads]) == 0 and ok
    for folder in folders:
        ok = check(folder, exe, reads) and ok
    print("mode check: " + ("all ok" if ok else "FAILED"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
