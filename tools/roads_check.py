#!/usr/bin/env python3
"""The road network for mod scripts (src/game/sa_roads.h, `map.road` and `map.route` in docs/MODS.md) against a small made-up one:
one-way streets, a bridge, two areas, an island, cut files. Seconds, no game.

    python3 tools/roads_check.py

Exits non-zero on a failure.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import headless  # noqa: E402

if __name__ == "__main__":
    headless.run_check(__doc__, "roads_check", ["tests/roads/roads_check.cpp", "src/game/sa_roads.cpp"], deps=["src/game/sa_roads.h"], label="roads-check")
