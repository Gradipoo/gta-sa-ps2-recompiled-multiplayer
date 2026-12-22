#!/usr/bin/env python3
"""CLEO-in-main.scm core check (tools/tests/cleo_scm_test.cpp): builds src/game/sa_cleo_scm_core.h with this computer's
C++ compiler and runs it - no game, no disc.

    python3 tools/cleo_scm_check.py

Exits non-zero on a failure.
"""
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import headless  # noqa: E402

SOURCES = ["tools/tests/cleo_scm_test.cpp"]
HEADERS = ["src/game/sa_cleo_scm_core.h"]


def main():
    headless.run_check(__doc__, "cleo_scm_check", SOURCES, exe_name="cleo_scm_test", deps=HEADERS, label="cleo-scm-check")


if __name__ == "__main__":
    main()
