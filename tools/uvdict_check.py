#!/usr/bin/env python3
"""Model files that begin with a UV animation dictionary (tools/tests/uvdict_test.cpp): builds the model readers with this
computer's C++ compiler and gives them synthetic files with and without the dictionary - no game, no disc.

    python3 tools/uvdict_check.py

Exits non-zero on a failure.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import headless  # noqa: E402

SOURCES = ["tools/tests/uvdict_test.cpp", "src/core/rw/rwpc.cpp", "src/game/sa_mod_formats.cpp", "src/game/sa_modconv.cpp",
           "src/game/sa_carlogic.cpp"]
HEADERS = ["src/core/rw/rwpc.h", "src/game/sa_mod_formats.h", "src/game/sa_carlogic.h"]

if __name__ == "__main__":
    headless.run_check(__doc__, "uvdict_check", SOURCES, exe_name="uvdict_test", deps=HEADERS, label="uvdict-check")
