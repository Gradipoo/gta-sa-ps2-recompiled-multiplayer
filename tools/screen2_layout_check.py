#!/usr/bin/env python3
"""The second screen's layout (src/game/sa_screen2_layout.h), headless: tools/tests/screen2_layout_test.cpp.

    python3 tools/screen2_layout_check.py

Seven screen sizes, 0-4 buttons, with and without the HUD: everything stays on the screen, nothing overlaps, the radar keeps its
shape, the buttons are tall enough for a thumb. Exits non-zero on a failure. The whole feature: tools/screen2_check.py.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import headless  # noqa: E402

if __name__ == "__main__":
    headless.run_check(__doc__, "screen2_layout_check", ["tools/tests/screen2_layout_test.cpp"], deps=["src/game/sa_screen2_layout.h"])
