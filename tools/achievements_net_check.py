#!/usr/bin/env python3
"""The achievements' network, sign-in, token store and session on a computer (tests/achievements/net_check.cpp, the fake server
tests/achievements/fake_ra_server.py, src/util/https.cpp, src/core/achievements/{net,store,account}.cpp, src/core/achievements/session.cpp).

Starts the fake server on 127.0.0.1 (made-up user, password, token, game and set; nothing leaves the machine; no account), builds
and runs the check, then runs the planted-secret search over every file the project's report tools produce (--secrets).

    python3 tools/achievements_net_check.py [--only https|store|account|badges|session|hash] [--no-secrets]

Exits non-zero on a failed check."""
import argparse
import hashlib
import os
import shutil
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import achievements_check as base  # noqa: E402  (the rcheevos objects)
import headless  # noqa: E402

ROOT = headless.ROOT
SOURCES = ["tests/achievements/net_check.cpp", "src/core/achievements/client.cpp", "src/core/achievements/net.cpp",
           "src/core/achievements/store.cpp", "src/core/achievements/account.cpp", "src/core/achievements/journal.cpp", "src/core/achievements/session.cpp",
           "src/util/https.cpp", "src/util/spawn.cpp"]
SET = os.path.join(ROOT, "tools", "achievements_debug_set.json")
USER, PASSWORD, TOKEN = "FakePlayer", "fake-pass-9f3k-not-real", "FAKE0TOKEN7c1d0e"


def build_net_check():
    src = base.source_dir()
    return headless.build_test(
        "achievements_net_check", SOURCES, deps=["src/core/achievements/*.h", "src/game/sa_achievements_*.h", "src/util/*.h", "tests/achievements/net_check.cpp"],
        libs=base.objects(src) + ["-lpthread"] + (["-framework", "CoreFoundation", "-framework", "Security"] if sys.platform == "darwin" else []),
        includes=[os.path.relpath(os.path.join(src, "include"), ROOT)], label="achievements-net-check",
        flags=headless.FLAGS + ("-Wno-sign-compare",), incremental=False)


class Server:
    """The fake server as a child process (stopped by this program only)."""

    def __init__(self):
        self.p = subprocess.Popen([sys.executable, "-I", os.path.join(ROOT, "tests", "achievements", "fake_ra_server.py"), "--set", SET],
                                  stdout=subprocess.PIPE, text=True)
        line = self.p.stdout.readline().strip()
        if not line.startswith("PORT "):
            self.stop()
            sys.exit("achievements_net_check: the fake server did not start")
        self.port = int(line.split()[1])

    def stop(self):
        self.p.terminate()
        try:
            self.p.wait(5)
        except subprocess.TimeoutExpired:
            self.p.kill()

    def __enter__(self):
        return self

    def __exit__(self, *a):
        self.stop()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--only", default="")
    ap.add_argument("--no-secrets", action="store_true")
    a = ap.parse_args()
    exe = build_net_check()
    scratch = tempfile.mkdtemp(prefix="ach-net-")
    fails = 0
    try:
        with Server() as srv:
            out = subprocess.run([exe, str(srv.port), scratch] + ([a.only] if a.only else []), text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT).stdout
            print(out, end="")
            fails += out.count("\nFAIL") + (1 if out.startswith("FAIL") else 0)
            if "checks," not in out:
                fails += 1
            for line in out.splitlines():
                if line.startswith("HASH "):  # the md5 of boot name + bytes, as RetroAchievements does it for a PS2 disc
                    want = hashlib.md5(b"SLUS_209.46" + b"\x7fELF" + b"a" * 100).hexdigest()
                    ok = line.split()[1] == want
                    print(("ok   " if ok else "FAIL ") + "hash: md5(boot name + executable) matches Python's")
                    fails += 0 if ok else 1
        if not a.no_secrets and not a.only:
            import achievements_secrets_check as sec
            fails += sec.run(exe, scratch)
    finally:
        shutil.rmtree(scratch, ignore_errors=True)
    print("FAILED" if fails else "all ok")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
