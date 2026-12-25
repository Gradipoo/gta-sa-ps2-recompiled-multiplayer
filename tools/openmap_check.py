#!/usr/bin/env python3
"""The Open map mod, headless check (tests/openmap/check.cpp, src/game/sa_openmap.h): who decides whether the map is open, alone, as
the host and as a guest, in and out of missions. No game, no disc.

    python3 tools/openmap_check.py

Exits non-zero on a failed check."""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import headless  # noqa: E402

if __name__ == "__main__":
    headless.run_check(__doc__, "openmap", ["tests/openmap/check.cpp"], deps=["src/game/sa_openmap.h"], label="openmap")
