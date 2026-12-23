#!/usr/bin/env python3
"""The disc's and the mods' lines of a text IPL stay apart, so that a save finds the buildings and spray tags it names
(alignIplToDisc and markSaveOrder in src/game/sa_mapmods.cpp, docs/MODS_MAPS.md "Saves and map mods"), headless: builds and runs
tests/mapmods/save_order_check.cpp on made-up lines. The game itself: tools/mods_mapsave_live.py.

    python3 tools/mods_mapsave_check.py
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import headless  # noqa: E402

if __name__ == "__main__":
    headless.run_check(__doc__, "mods_mapsave_check", ["tests/mapmods/save_order_check.cpp", "src/game/sa_mapmods.cpp"])
