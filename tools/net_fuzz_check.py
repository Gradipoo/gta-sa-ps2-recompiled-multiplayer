#!/usr/bin/env python3
"""Multiplayer against a hostile player who knows the join code (docs/MULTIPLAYER.md "Rules for what comes in"): builds tests/net/net_fuzz.cpp
with the address and undefined behaviour checks and gives a host, two guests, the pasted texts and the meeting point's answers inputs made to
break them. No disc, no build of the game, no network, no socket.

    python3 tools/net_fuzz_check.py                  # 20 seconds
    python3 tools/net_fuzz_check.py --seconds 1800   # after a change of src/net

With a clang that has libFuzzer (macOS: Homebrew's llvm) it learns which inputs reach new code and keeps them in build/net_fuzz/; else the
inputs are random. Exits non-zero when something broke; the input lies in build/net_fuzz/ then, and the program takes it as an argument.
"""
import argparse
import glob
import os
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import headless  # noqa: E402

OUT = os.path.join(headless.ROOT, "build", "net_fuzz")
FLAGS = ["-std=c++17", "-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined"]


def build_fuzzer(compiler, more, exe):
    """False: it does not compile with `more`."""
    parts = []
    for source, flags in (("src/net/udp.cpp", ["-DUdp=RealUdp"]), ("src/util/https.cpp", []), ("src/util/spawn.cpp", [])):
        parts.append(os.path.join(OUT, os.path.basename(source) + ".o"))
        if subprocess.call([compiler, *FLAGS, *flags, "-Isrc", "-c", source, "-o", parts[-1]], cwd=headless.ROOT):
            return False
    quiet = subprocess.DEVNULL if "-fsanitize=fuzzer" in more else None
    return not subprocess.call([compiler, *FLAGS, *more, "-Isrc", "tests/net/net_fuzz.cpp", *parts, "-lpthread", "-o", exe], cwd=headless.ROOT, stderr=quiet)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--seconds", type=int, default=20)
    seconds = parser.parse_args().seconds
    if os.name == "nt":
        print("SKIP: not on Windows (macOS and Linux have the checks this needs)")
        return 77
    corpus, exe = os.path.join(OUT, "inputs"), os.path.join(OUT, "net_fuzz")
    os.makedirs(corpus, exist_ok=True)
    for clang in filter(None, [*sorted(glob.glob("/opt/homebrew/opt/llvm*/bin/clang++")), shutil.which("clang++")]):
        if build_fuzzer(clang, ["-fsanitize=fuzzer"], exe):
            return subprocess.call([exe, corpus, f"-max_total_time={seconds}", "-max_len=3000", "-len_control=20", "-timeout=20", "-verbosity=0",
                                    "-print_final_stats=1", f"-artifact_prefix={OUT}/broken-"])
    compiler = headless.compiler()
    if not compiler or not build_fuzzer(compiler, ["-DSA_FUZZ_PLAIN"], exe):
        sys.exit("net_fuzz_check: build failed")
    return subprocess.call([exe, str(seconds)])


if __name__ == "__main__":
    sys.exit(main())
