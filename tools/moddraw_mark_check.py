#!/usr/bin/env python3
"""The chain mark's wide imm (third_party/PS2Recomp .../ps2_chain_mark.h: markQword / markImm), which carries the host
mod drawer's mesh index (src/game/sa_moddraw.cpp), desktop headless (tests/moddraw_mark/check.cpp; header only: no game).

    python3 tools/moddraw_mark_check.py

Exits non-zero on a failure.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import headless  # noqa: E402

if __name__ == "__main__":
    headless.run_check(__doc__, "moddraw_mark_check", ["tests/moddraw_mark/check.cpp"],
                       includes=("third_party/PS2Recomp/ps2xRuntime/include", "third_party/PS2Recomp/ps2xRuntime/host_include"), flags=headless.FLAGS + ("-Wextra", "-Werror"),
                       incremental=False)
