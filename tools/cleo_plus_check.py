#!/usr/bin/env python3
"""CLEO+ commands check (tools/tests/cleo_plus_test.cpp): builds src/game/sa_cleo_plus.cpp with this computer's C++ compiler and
runs it over a fake script environment (switch tables, ini files, lists, distance tests, key edges, people and their tasks in a fake game
memory, the stand-in for Urbanize's plug-in over made-up lists) - no game, no disc.

    python3 tools/cleo_plus_check.py

The in-game check is a hidden run with tests/cleo/plus.txt (tools/cleo_plus_live.py). Exits non-zero on a failure.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import headless  # noqa: E402

SOURCES = ["tools/tests/cleo_plus_test.cpp", "src/game/sa_cleo_plus.cpp", "src/game/sa_cleo_ext.cpp", "src/game/sa_cleo_urbanize.cpp", "src/game/sa_cleo_memshim.cpp", "src/game/sa_modsettings.cpp", "src/platform/touch/touch_json.cpp"]
HEADERS = ["src/game/sa_cleo_holds.h", "src/game/sa_cleo_plus.h", "src/game/sa_cleo_urbanize.h", "src/game/sa_cleo_memshim.h", "src/game/sa_modsettings.h", "src/game/sa_addr.h"]

if __name__ == "__main__":
    headless.run_check(__doc__, "cleo_plus_check", SOURCES, exe_name="cleo_plus_test", deps=HEADERS, label="cleo-plus-check")
