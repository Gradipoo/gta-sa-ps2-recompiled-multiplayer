#!/usr/bin/env python3
"""The example mod multiplayer-race without a game: its Lua files and the real API prelude run in up to four made-up games that send
each other messages, drive along the checkpoints, die, leave and cheat (tests/race_mod/race_check.lua). Seconds.

    python3 tools/race_mod_check.py

Exits non-zero on a failure. The real game: tools/race_live_check.py.
"""
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import headless  # noqa: E402
from lua_hud_check import lua_library  # noqa: E402

if __name__ == "__main__":
    import argparse
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter).parse_args()
    exe = headless.build_test("race_mod_check", ["tests/race_mod/lua_main.cpp"], includes=["third_party/lua"], libs=[lua_library()])
    sys.exit(subprocess.call([exe, os.path.join(headless.ROOT, "tests", "race_mod", "race_check.lua"), headless.ROOT]))
