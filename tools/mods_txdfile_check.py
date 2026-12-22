#!/usr/bin/env python3
"""IDE lines of a mod that name a texture dictionary the game has no file for (Remapper::dropMissingTxds in
src/game/sa_mapmods.cpp, docs/MODS_MAPS.md "Dictionary files the game does not have"), headless: builds and runs
tests/mapmods/txd_files_check.cpp on made-up lines. The game itself: tools/mods_txdfile_live.py.

    python3 tools/mods_txdfile_check.py
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import headless  # noqa: E402

if __name__ == "__main__":
    headless.run_check(__doc__, "mods_txdfile_check", ["tests/mapmods/txd_files_check.cpp", "src/game/sa_mapmods.cpp"])
