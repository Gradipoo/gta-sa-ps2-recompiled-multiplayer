#!/usr/bin/env python3
"""Emotes NPCs react to, headless check (tests/emotes/check.cpp, src/game/sa_emotes_core.h): the reaction rules (stacking,
escalation to a brawl, cops warning then chasing, flinches, cooldowns, talk answers), the co-op message 13 wire sizes, and that
the same emote gives the same decisions on every game. No game, no disc.

    python3 tools/emotes_check.py

Exits non-zero on a failed check."""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import headless  # noqa: E402

if __name__ == "__main__":
    headless.run_check(__doc__, "emotes", ["tests/emotes/check.cpp"], deps=["src/game/sa_emotes_core.h"], label="emotes")
