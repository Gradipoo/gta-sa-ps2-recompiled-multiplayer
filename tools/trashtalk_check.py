#!/usr/bin/env python3
"""CJ Trash Talk headless check (tests/trashtalk/check.cpp, src/game/sa_trashtalk_core.h): the host's referee (heat, the
pile-on, the fight, who is out, who wins), the co-op message 12 wire sizes, and the bystander picks every game makes alike.
No game, no disc.

    python3 tools/trashtalk_check.py

Exits non-zero on a failed check."""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import headless  # noqa: E402

if __name__ == "__main__":
    headless.run_check(__doc__, "trashtalk", ["tests/trashtalk/check.cpp"], deps=["src/game/sa_trashtalk_core.h"], label="trashtalk")
