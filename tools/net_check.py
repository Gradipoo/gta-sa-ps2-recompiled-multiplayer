#!/usr/bin/env python3
"""Multiplayer without the game (docs/MULTIPLAYER.md): builds tests/net/net_test.cpp and src/net/ with this computer's C++
compiler and runs it: the packets (round trip, cut off, damaged, random), addresses, the interpolation, and whole sessions over
127.0.0.1 (four and eight players, a full game, the host's upload, a flood, a timeout, a bad line), "Check connection" and what the firewall's rules mean. A few seconds; no disc, no build of the game.

    python3 tools/net_check.py

Exits non-zero on a failure. With two or three real games: tools/net_live_check.py.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import headless  # noqa: E402

SOURCES = ["tests/net/net_test.cpp", "src/net/session.cpp", "src/net/finder.cpp", "src/net/udp.cpp", "src/net/reach.cpp", "src/net/firewall.cpp"]

# the address / undefined behaviour checks: on macOS and Linux every clang and gcc has them
SANITIZE = () if os.name == "nt" else ("-fsanitize=address,undefined", "-fno-sanitize-recover=undefined")
BUILD = dict(deps=["src/net/*.h", "src/util/bytes.h", "src/util/clock.h", "src/util/env.h", "src/util/sha256.h"], flags=headless.FLAGS + ("-Wextra",) + SANITIZE,
             libs=("-lws2_32", "-liphlpapi", "-lole32", "-loleaut32", "-lshell32", "-lwinmm") if os.name == "nt" else ())

if __name__ == "__main__":
    headless.run_check(__doc__, "net_check", SOURCES, **BUILD)
