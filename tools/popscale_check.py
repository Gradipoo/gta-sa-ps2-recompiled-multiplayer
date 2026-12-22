#!/usr/bin/env python3
"""Headless check of the population settings' arithmetic (src/game/sa_popscale.h): people on foot are scaled outside and left alone inside,
and a scaled cap never stays behind. No game needed.

    python3 tools/popscale_check.py
"""
import headless

if __name__ == "__main__":
    headless.run_cpp_test("popscale_check", ["tools/tests/popscale_test.cpp"])
