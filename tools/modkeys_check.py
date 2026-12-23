#!/usr/bin/env python3
"""The Mod keys scan check (tests/modkeys/modkeys_check.cpp, docs/MODS.md "Mod keys"): builds the plain C++ scanner of
src/core/mods/mod_keys_scan (CLEO bytes, Lua text, ini text to keys) with this computer's C++ compiler - no SDL, no game, no
mod files (the inputs are synthetic bytes written in the test) - and runs it.

    python3 tools/modkeys_check.py

Also runs tools/modkeymap_check.py (the stored key changes of the same page: rules, words, pad targets, a damaged file).

Exits non-zero on a failure.
"""
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import headless  # noqa: E402

if __name__ == "__main__":
    here = os.path.dirname(os.path.abspath(__file__))
    if subprocess.call([sys.executable, os.path.join(here, "modkeymap_check.py")]) != 0:  # not os.system: cmd.exe mangles a quoted program path
        sys.exit(1)
    headless.run_check(__doc__, "modkeys_check", ["tests/modkeys/modkeys_check.cpp", "src/core/mods/mod_keys_scan.cpp"],
                       label="modkeys-check",
                       deps=["src/core/mods/mod_keys_scan.h", "src/core/input/vk.h", "src/util/kv.h", "src/util/str.h"])
