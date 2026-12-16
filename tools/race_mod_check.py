#!/usr/bin/env python3
"""The example mod multiplayer-race without a game: its Lua files and the real API prelude run in up to eight made-up games that send
each other messages, drive along the checkpoints, die, leave and cheat (tests/race_mod/race_check.lua). Before that its texts: every one
(T"...", K"...") is in all words_*.lua, with the same %s and %d in the same order, and nothing in there is unused. Seconds.

    python3 tools/race_mod_check.py

Exits non-zero on a failure. The real game: tools/race_live_check.py.
"""
import glob
import os
import re
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import headless  # noqa: E402
from lua_hud_check import lua_library  # noqa: E402

SCRIPTS = os.path.join(headless.ROOT, "examples", "mods", "multiplayer-race", "scripts")


def read(path):
    with open(path, encoding="utf-8") as f:
        return f.read()


def texts():
    """The number of faults in the translations."""
    files = sorted(glob.glob(os.path.join(SCRIPTS, "*.lua")))
    used = {m for p in files if not os.path.basename(p).startswith("words") for m in re.findall(r'\b[TK]\(?"([^"]*)"', read(p))}
    faults = []
    # what the game answers and the mod only passes on (map.route)
    faults += ["the game says %r, the mod has no text for it" % t for t in re.findall(r'return "([a-z][a-z ]+)";', read(os.path.join(headless.ROOT, "src", "game", "sa_roads.cpp"))) if t not in used]
    languages = [p for p in files if os.path.basename(p).startswith("words_")]
    menus = [os.path.basename(p)[:-5] for p in glob.glob(os.path.join(headless.ROOT, "src", "ui", "lang", "*.lang"))]
    faults += ["no words_*.lua for the menus' language " + c for c in menus if c != "en" and os.path.join(SCRIPTS, "words_%s.lua" % c.replace("-", "_")) not in languages]
    for p in languages:
        pairs, name = re.findall(r'^  \["([^"]*)"\] = "([^"]*)",$', read(p), re.M), os.path.basename(p)
        words = dict(pairs)
        faults += ["%s: twice: %r" % (name, k) for k in words if [a for a, _ in pairs].count(k) > 1]
        faults += ["%s: missing: %r" % (name, k) for k in sorted(used - set(words))]
        faults += ["%s: not used: %r" % (name, k) for k in words if k not in used]
        faults += ["%s: %%s, %%d differ: %r -> %r" % (name, k, v) for k, v in pairs if re.findall("%.", k) != re.findall("%.", v) or not v]
    print("\n".join("FAIL " + f for f in faults) or "ok   %d texts in %d languages" % (len(used), len(languages)))
    return len(faults)


if __name__ == "__main__":
    import argparse
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter).parse_args()
    exe = headless.build_test("race_mod_check", ["tests/race_mod/lua_main.cpp"], includes=["third_party/lua"], libs=[lua_library()])
    faults = texts()
    sys.exit(subprocess.call([exe, os.path.join(headless.ROOT, "tests", "race_mod", "race_check.lua"), headless.ROOT]) or (1 if faults else 0))
