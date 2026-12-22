#!/usr/bin/env python3
"""The stored part of the mod key remapping (tests/modkeymap/modkeymap_check.cpp, docs/MODS.md "Changing a mod's keys"): builds
src/core/mods/mod_keymap_core (rules, words, pad targets, reset, damaged file, readme mentions) with this computer's C++ compiler - no SDL,
no game, no mod files (synthetic text) - and runs it.

    python3 tools/modkeymap_check.py

Exits non-zero on a failure.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import headless  # noqa: E402

if __name__ == "__main__":
    headless.run_check(__doc__, "modkeymap_check", ["tests/modkeymap/modkeymap_check.cpp", "src/core/mods/mod_keymap_core.cpp"],
                       label="modkeymap-check",
                       deps=["src/core/mods/mod_keymap_core.h", "src/util/kv.h", "src/util/str.h"])
