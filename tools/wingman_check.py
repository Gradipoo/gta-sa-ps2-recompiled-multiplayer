#!/usr/bin/env python3
"""Wingman, headless check (tests/wingman/check.cpp, src/game/sa_wingman_core.h): the person's taste, a round's score at the edges
of the beat window, the totals and endings, the backup and heckle caps, the slap and its knockout roll, where the two CJs stand,
and the co-op message 14 and 15 wire sizes. No game, no disc.

    python3 tools/wingman_check.py

Exits non-zero on a failed check."""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import headless  # noqa: E402

if __name__ == "__main__":
    headless.run_check(__doc__, "wingman", ["tests/wingman/check.cpp"], deps=["src/game/sa_wingman_core.h", "src/game/sa_coopmods.h"], label="wingman")
