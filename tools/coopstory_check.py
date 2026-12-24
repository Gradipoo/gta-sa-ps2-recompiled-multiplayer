#!/usr/bin/env python3
"""Co-op story missions, headless check (tests/coopstory/check.cpp, src/game/sa_coopstory_core.h): the cutscene skip vote (more than half
of the players, one vote each, a leaver's vote dropped, a vote per cutscene), the pad press edge, where joiners stand beside the host,
the script operand readers (0417's mission index, LOAD_CUTSCENE's name), where a joiner's car goes, the mission's police limits and doors, and the co-op message 18 wire sizes. No game, no disc.

    python3 tools/coopstory_check.py

Exits non-zero on a failed check."""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import headless  # noqa: E402

if __name__ == "__main__":
    headless.run_check(__doc__, "coopstory", ["tests/coopstory/check.cpp"], deps=["src/game/sa_coopstory_core.h"], label="coopstory")
