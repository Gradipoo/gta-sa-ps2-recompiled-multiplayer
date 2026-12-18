#!/usr/bin/env python3
"""Co-op mod switches, headless check (tests/coopmods/check.cpp, src/game/sa_coopmods.cpp): the host's list and its version
bytes, a joiner following the host (and keeping the host's choice while the host is quiet), an older host counting as version 1,
a mod of another version sitting out with a note, and leaving the game. No game, no disc.

    python3 tools/coopmods_check.py

Exits non-zero on a failed check."""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import headless  # noqa: E402

if __name__ == "__main__":
    headless.run_check(__doc__, "coopmods", ["tests/coopmods/check.cpp"], deps=["src/game/sa_coopmods.h", "src/game/sa_coopmods.cpp"],
                       includes=["third_party/PS2Recomp/ps2xRuntime/include"], label="coopmods")
