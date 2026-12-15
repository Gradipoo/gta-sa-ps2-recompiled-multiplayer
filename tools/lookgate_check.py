#!/usr/bin/env python3
"""Co-op look gate, desktop headless (tests/lookgate/check.cpp): when CClothes::RebuildPlayer may run for a co-op look
(never with CUTSCENE.NM loaded) and the held-back looks (latest per player wins). Builds with this computer's C++ compiler
(src/game/sa_lookgate.h only: no game).

    python3 tools/lookgate_check.py

Exits non-zero on a failure.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import headless  # noqa: E402

if __name__ == "__main__":
    headless.run_check(__doc__, "lookgate_check", ["tests/lookgate/check.cpp"], deps=["src/game/sa_lookgate.h"])
