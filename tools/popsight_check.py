#!/usr/bin/env python3
"""Headless check of when realistic spawning asks for the line of sight again (tests/popsight/check.cpp,
src/game/sa_popspawn_sight.h): tests per second and the longest age of an answer at 20 to 120 fps and with uneven frames, old
rule against new; how long an entity seen in view is held back. No game; tools/popwatch_check.py is the check in the game.

    python3 tools/popsight_check.py

Exits non-zero on a failed check."""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import headless  # noqa: E402

if __name__ == "__main__":
    headless.run_check(__doc__, "popsight", ["tests/popsight/check.cpp"], deps=["src/game/sa_popspawn_sight.h"], label="popsight")
