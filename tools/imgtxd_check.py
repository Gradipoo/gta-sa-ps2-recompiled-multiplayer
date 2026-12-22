#!/usr/bin/env python3
"""Texture dictionaries read inside a mod's .img (src/game/sa_imgtxd.h) and the mod installers' one size rule
(src/core/mods/mod_limits.h): builds and runs tests/imgtxd, and compares the disk reserve with tools/mods.py's.

    python3 tools/imgtxd_check.py
"""
import os
import re
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import headless  # noqa: E402
import mods  # noqa: E402


def main():
    text = open(os.path.join(headless.ROOT, "src", "core", "mods", "mod_limits.h"), encoding="utf-8").read()
    bad = int(re.search(r"kDiskReserve = (\d+)ull << 20", text).group(1)) << 20 != mods.DISK_RESERVE
    print("%s kDiskReserve is the same in tools/mods.py" % ("FAIL" if bad else "ok  "))
    out = os.path.join(headless.ROOT, "build", "imgtxd_check")
    exe = headless.build_test("imgtxd_check", ["tests/imgtxd/imgtxd_check.cpp", *headless.MOD_INSTALLER], out_dir=out,
                              deps=["src/game/sa_imgtxd.h", "src/core/mods/mod_limits.h", "src/core/mods/mod_install.h", "src/core/mods/mod_external.h"],
                              flags=headless.FLAGS + ("-Wextra",), label="imgtxd-check")
    sys.exit(subprocess.call([exe, os.path.join(out, "tmp")]) or bool(bad))


if __name__ == "__main__":
    main()
