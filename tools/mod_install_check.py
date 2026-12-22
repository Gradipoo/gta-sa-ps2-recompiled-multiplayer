#!/usr/bin/env python3
"""The phone / tablet mod installer's desktop test (tests/mod_install/mod_install_check.cpp): builds the plain C++
installer (src/core/mods/mod_install.cpp, the one the Android and iOS launchers call) with this computer's C++ compiler and
zlib - no SDL, no game, no phone - and runs it: zip slip, links, sizes, file types, layouts, enable / disable, remove.

    python3 tools/mod_install_check.py

Exits non-zero on a failure.
"""
import argparse
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import headless  # noqa: E402

ROOT = headless.ROOT
SOURCES = ["tests/mod_install/mod_install_check.cpp", *headless.MOD_INSTALLER]
HEADERS = ["src/core/mods/mod_install.h", "src/core/mods/mod_clickteam.h", "src/core/mods/mod_install_zlib.h", "src/core/mods/mod_external.h", "src/util/unarc*.h"]


def main():
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter).parse_args()
    out = os.path.join(ROOT, "build", "mod_install_check")
    zflags, zlibs = headless.zlib_args("mod_install_check")
    exe = headless.build_test("mod_install_check", SOURCES, out_dir=out, deps=HEADERS, flags=headless.FLAGS + ("-Wextra", *zflags), libs=zlibs,
                             label="mod-install-check", fail_hint=" (needs zlib's header and library)")
    # RAR fixtures (stored, no filters; tools/rar_fixture.py): an installed unpacker and the built-in reader
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import rar_fixture
    env = dict(os.environ)
    env["MOD_INSTALL_RAR"] = os.path.join(out, "tiny.rar")
    env["MOD_INSTALL_RAR_SLIP"] = os.path.join(out, "slip.rar")
    open(env["MOD_INSTALL_RAR"], "wb").write(rar_fixture.tiny_car())
    open(env["MOD_INSTALL_RAR_SLIP"], "wb").write(rar_fixture.make_rar({"../evil.dff": b"x" * 20, "Slip/ok.dff": b"RWDFF" * 20}))
    import clickteam_fixture  # Install Creator installers, made here
    env["MOD_INSTALL_CLICKTEAM"] = clickteam_fixture.write_installers(os.path.join(out, "clickteam"))
    sys.exit(subprocess.call([exe], env=env))


if __name__ == "__main__":
    main()
