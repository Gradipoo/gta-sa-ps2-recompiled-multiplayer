#!/usr/bin/env python3
"""Converted functions give the same results with and without runtime/ps2_guest_fast.h (docs/PERFORMANCE.md "The converted code's own
machine code").

    python3 tools/guest_fast_check.py [--tree build/release] [--first 0] [--count 400] [--step 1500]

Compiles the same converted functions twice, runs both programs on the same made-up registers and memory and compares a running number
over every register, every store, every call and what was in memory. --step N: `count` functions from every N-th one on (0: only one
group). Needs generated code and a configured build (its include folders). Exit 1 on a difference.
"""
import argparse
import json
import os
import re
import shlex
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import recompile  # noqa: E402
import toolchain as tc  # noqa: E402

RUNTIME = os.path.join(tc.ROOT, "third_party", "PS2Recomp", "ps2xRuntime")
HEADERS = ("ps2_runtime_macros.h", "ps2_runtime.h", "ps2_recompiled_functions.h", "ps2_recompiled_stubs.h", "ps2_syscalls.h", "ps2_stubs.h")
BASE, END = 0x100000, 0x800000


def command(tree):
    """The compiler and the options the build compiles the converted code with, without its optimisation and output"""
    with open(os.path.join(tree, "compile_commands.json"), encoding="utf-8") as f:
        entry = next(c for c in json.load(f) if re.search(r"register_functions(_part00)?\.cpp$", c["file"]))
    words = shlex.split(entry["command"].replace("\\", "/"))
    start = next(i for i, w in enumerate(words) if re.search(r"clang(\+\+)?(\.exe)?$", w, re.I))
    keep, take = [words[start]], False
    for w in words[start + 1:]:
        if take or w.startswith(("-D", "-I", "-std", "-m", "-arch", "-f", "--target")) and not w.startswith(("-fprofile", "-flto")):
            keep.append(w)
            take = False
        take = take or w in ("-arch", "-isysroot", "-isystem")
        if take and keep[-1] != w:
            keep.append(w)
    return keep


def memory_program(functions, chosen, fast, listed):
    lines = ['#include "%s"' % h for h in HEADERS]
    if fast:
        lines += ['#define PS2_GUEST_FUNCTIONS "%s"' % listed, '#include "runtime/ps2_guest_fast.h"']
    lines.append('#include "guest_fast_rig.h"')
    lines += ['#include "%s.cpp"' % name for _, name in chosen]
    names = {name for _, name in chosen}
    lines += ["PS2_GUEST_CC void %s(uint8_t *, R5900Context *, PS2Runtime *) {}" % n for _, n in functions if n not in names]
    lines += ["const uint32_t g_ps2RecompiledFunctionTableBase = %du;" % BASE, "const uint32_t g_ps2RecompiledFunctionTableEnd = %du;" % END,
              "const uint32_t g_ps2RecompiledFunctionTableSlotCount = %du;" % ((END - BASE) // 4),
              "PS2Runtime::RecompiledFunction g_ps2RecompiledFunctionTable[%d] = {};" % ((END - BASE) // 4),
              "int main() { return rig::runAll({"]
    lines += ['{"%s", %s, %su},' % (n, n, a) for a, n in chosen]
    return "\n".join(lines + ["}, g_ps2RecompiledFunctionTable, g_ps2RecompiledFunctionTableBase); }"]) + "\n"


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--tree", default=tc.BUILD_DIR)
    p.add_argument("--first", type=int, default=0)
    p.add_argument("--count", type=int, default=400)
    p.add_argument("--step", type=int, default=1500)
    a = p.parse_args()
    ee = os.path.join(recompile.generated_root(), "ee")
    with open(os.path.join(ee, "ps2_recompiled_functions.h"), encoding="utf-8") as f:
        functions = [(m[2], m[1]) for m in re.finditer(r"void (\w+_(0x[0-9a-f]+))\(", f.read())]
    out = os.path.join(tc.BUILD, "guest_fast_check")
    os.makedirs(out, exist_ok=True)
    listed = os.path.join(out, "functions.inc").replace(os.sep, "/")
    with open(listed, "w", encoding="utf-8") as f:
        f.writelines("PS2_GUEST_FUNCTION(%su, %s)\n" % fn for fn in functions)
    base = command(a.tree) + ["-w", "-O1", "-I" + ee, "-I" + os.path.join(RUNTIME, "host_include"), "-I" + os.path.join(tc.ROOT, "tests", "guest_fast")]
    env, different, checked = tc.build_env(), 0, 0
    for first in range(a.first, len(functions) if a.step else a.first + 1, a.step or 1):
        chosen, said = functions[first:first + a.count], []
        for kind in ("plain", "fast"):
            source, exe = os.path.join(out, kind + ".cpp"), os.path.join(out, tc.exe(kind))
            with open(source, "w", encoding="utf-8") as f:
                f.write(memory_program(functions, chosen, kind == "fast", listed))
            if subprocess.call(base + [source, "-o", exe], env=env) != 0:
                sys.exit("guest_fast_check: the %s program did not build" % kind)
            said.append(subprocess.run([exe], capture_output=True, text=True, timeout=900).stdout.splitlines())
        plain, fast = said
        if len(plain) != len(chosen) or len(fast) != len(chosen):
            sys.exit("guest_fast_check: a program stopped early (%d and %d of %d functions)" % (len(plain), len(fast), len(chosen)))
        wrong = next((x.split()[0] for x, y in zip(plain, fast) if x != y), None)
        checked += len(chosen)
        different += wrong is not None
        print("%5d-%-5d %s" % (first, first + len(chosen) - 1, "same" if wrong is None else "DIFFERENT from %s on" % wrong), flush=True)
    print("guest_fast_check: %d functions, %s" % (checked, "%d groups differ" % different if different else "all the same"))
    return 1 if different else 0


if __name__ == "__main__":
    sys.exit(main())
