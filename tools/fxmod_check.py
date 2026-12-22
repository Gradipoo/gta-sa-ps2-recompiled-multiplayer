#!/usr/bin/env python3
"""The effects of mods' check (tools/tests/fxmod_test.cpp, src/game/sa_fxmod.h): the effects list merge and the console
textures made from a mod's pictures, on made-up files. No game, no disc.

    python3 tools/fxmod_check.py

Exits non-zero on a failure. (Run the built test with an own disc's MODELS/EFFECTS.FXP and EFFECTS.TXD as arguments to
also compare a made texture with the disc's own, byte for byte.)
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import headless  # noqa: E402

if __name__ == "__main__":
    headless.run_check(__doc__, "fxmod_check", ["tools/tests/fxmod_test.cpp", "src/core/rw/teximage.cpp", "src/core/rw/rwpc.cpp"],
                       deps=["src/game/sa_fxmod.h", "src/core/rw/teximage.h"], label="fxmod-check")
