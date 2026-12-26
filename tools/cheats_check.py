#!/usr/bin/env python3
"""[sa fork] The original cheats, headless check (tests/cheats/check.cpp, src/game/sa_cheats_core.h, src/game/sa_trainer_lists.cpp): the menu has
every cheat of the game's table, what the host has on comes over the network whole or not at all, and a guest's game ends up with the same switches
as the host's, also where the game's cheats switch each other. No game, no disc.

    python3 tools/cheats_check.py

Exits non-zero on a failed check."""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import headless  # noqa: E402

if __name__ == "__main__":
    headless.run_check(__doc__, "cheats", ["tests/cheats/check.cpp", "src/game/sa_trainer_lists.cpp"], deps=["src/game/sa_cheats_core.h", "src/game/sa_trainer_lists.h"],
                       label="cheats")
