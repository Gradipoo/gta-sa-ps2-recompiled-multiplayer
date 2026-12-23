#!/usr/bin/env python3
"""Reads the whole call stacks SA_PROFILE_STACKS=<file> wrote (src/debug/profiler.cpp; Windows and macOS) and prints where the game
thread's time goes, so that the long tail of small functions can be read too:

  - by subsystem: every sample counted once, under the innermost function of its stack that SUBSYSTEMS names
  - inclusive: the samples with a function anywhere on the stack (a function and everything it calls)
  - self: the samples in the function itself
  - --under ADDR|NAME: the functions called directly by one function, inclusive (read the main loop's steps with it)
  - --callers ADDR|NAME: who calls one function (nearest caller, then the subsystem)
  - --tree ADDR|NAME: the calls below one function, inclusive, branches under --min percent left out
  - --classes: the frame by class (CPed, CTask*, CEvent*, CAE*, Rp*, Rw* ...). "with": samples with the class anywhere on the stack,
    each counted once, so a class and the classes it calls overlap. "own": the sample belongs to the innermost named class, host
    code (memcpy, hooks) included: this column adds up to 100 %. "self": the innermost function itself is the class's
  - --class NAME: the functions of one class or family through which it is entered, inclusive, each sample once

    SA_PROFILE=5 SA_PROFILE_STACKS=stacks.txt <the game>
    python3 tools/profile_tree.py stacks.txt --exe build/sa
    python3 tools/profile_tree.py stacks.txt --under 0x243370

--exe: macOS names its own functions by offset; `nm` of the same executable turns them into names (a Windows file has names).
--from / --to: only report windows that ended in this span (seconds since the profiler started).
--fps N: the frame rate of that span; shares are printed in milliseconds of a frame too (waiting included, as in the samples).
Names: src/game/sa_addr.h and, where the private name table exists, the game's own names; without it everything still works by address,
only the class views need it.
"""
import argparse
import bisect
import collections
import csv
import os
import re
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sa_paths  # noqa: E402

# (subsystem, functions): a guest address, or the start of a host function's name. The innermost match of a stack wins.
# Found by reading the call tree (--under) from the frame function 0x246610 down; a function without a name there is described here.
SUBSYSTEMS = [
    ("waiting (VBlank, frame cap)", ["cond_wait", "cvwait", "WaitForSingleObject", "WaitForAlert", "SleepConditionVariable"]),
    ("sound: the IOP emulation", ["ps2x::iop::", "handleIopRpc", "advanceIopEeCycles"]),
    ("sound: the game's side", [0x580730, 0x56A5E0]),
    ("DMA kick: the frame's list to the renderer", ["PS2Memory::writeIORegister", 0x34DC80, 0x34D028, 0x33D8A0]),
    ("collision", [0x24F110, 0x1239E0, 0x123770, 0x284420, 0x2821C0]),
    ("physics without the collision tests", [0x24E450]),
    ("animation blending", [0x22F520, 0x102930]),
    ("people", [0x18F190, 0x18F600, 0x194B00, 0x482390]),
    ("vehicles", [0x14A960, 0x14D7F0]),
    ("matrices of models (frame hierarchy)", [0x343EB0, 0x3441C0, 0x344090]),
    ("visibility and the render list", [0x26F490, 0x26F780, 0x271260, 0x270A00]),
    ("drawing: entities", [0x26FFF0, 0x26FB00, 0x231360]),
    ("drawing: see-through entities", [0x2926F0, 0x2922B0]),
    ("drawing: the rest of the scene", [0x246BA0]),
    ("drawing: effects", [0x246E80]),
    ("drawing: HUD and 2D", [0x246F60, 0x2AFFA0]),
    ("scripts", [0x1F9DD0, "sa_cleo", "cleo::"]),
    ("population and traffic", [0x1A84E0, 0x1C04C0, "gtasa::population"]),
    ("the world's other entities", [0x283760]),
    ("streaming", [0x2BFCD0, 0x2C1420]),
    ("camera", [0x21C780]),
    ("the game frame's other steps", [0x243370]),
    ("the render pass's other steps", [0x246610]),
    ("scheduler", ["EeScheduler::"]),
]
# families of the class view: (label, start of a class or of a free function's name); the first match wins, others stand alone
FAMILIES = [
    ("CTask*", re.compile(r"CTask")), ("CEvent*", re.compile(r"CEvent(?!Handler)")), ("CAE* (sound)", re.compile(r"CAE|CAudio")),
    ("Fx* (effects)", re.compile(r"Fx")), ("RpAnimBlend*, CAnim*", re.compile(r"RpAnimBlend|CAnim")),
    ("Rp* (RenderWare world)", re.compile(r"_?rp[A-Z]|Rp[A-Z]")), ("Rx* (RenderWare pipelines)", re.compile(r"_?rx[A-Z]|Rx[A-Z]")),
    ("Rw* (RenderWare core)", re.compile(r"_?rw[A-Z]|Rw[A-Z]|Sky")), ("Rt* (RenderWare tools)", re.compile(r"_?rt[A-Z]|Rt[A-Z]")),
    ("sce* (console library)", re.compile(r"_?i?sce[A-Z]")),
]
NOT_CODE = "(not a return address)"  # a link register the unwinder took for a caller: such frames are left out
MANGLED = re.compile(r"(?<=.)__(Q\d)?(\d+)(?=[A-Za-z_])")
# frames that only pass a call on
PASS_ON = re.compile(r"PS2Runtime::dispatchGuestBranch|eenative::selfCalling")


def demangled(name):
    """A compiler's name as Class::Function ('Process__5CGameFv' -> 'CGame::Process'); without a class only the function."""
    at = MANGLED.search(name)
    if at:
        size = int(at.group(2))
        cls = name[at.end():at.end() + size]
        if len(cls) == size:
            func, rest = name[:at.start()], name[at.end() + size:]
            if at.group(1):  # a class inside a class: the inner one follows
                inner = re.match(r"(\d+)", rest)
                cls += "." + rest[inner.end():inner.end() + int(inner.group(1))] if inner else ""
            return "%s::%s" % (cls, {"__ct": cls, "__dt": "~" + cls}.get(func, func))
    return re.sub(r"(?<=.)__F.*", "", name)


def class_of(name):
    """The class or family a plain name belongs to."""
    cls, colons, _ = name.partition("::")
    for label, start in FAMILIES:
        if start.match(cls):
            return label
    return re.sub(r"_(LT|GT|CM)_.*", "<>", cls) if colons else "(free functions)"


def private_names():
    """{address: name} from the private name table; empty where it does not exist."""
    path = os.path.join(sa_paths.ROOT, "internal", "research", "names", "functions_us.csv")
    if not os.path.isfile(path):
        return {}
    with open(path, encoding="utf-8", newline="") as fh:
        return {int(row["us_addr"], 16): demangled(row["name"]) for row in csv.DictReader(fh)}


def guest_names():
    """{address: name}: the private table where it exists, else the kFn constants of src/game/sa_addr.h."""
    out = private_names()
    with open(os.path.join(sa_paths.ROOT, "src", "game", "sa_addr.h"), encoding="utf-8") as fh:
        for name, addr in re.findall(r"\bkFn(\w+) = (0x[0-9A-Fa-f]+)u", fh.read()):
            out.setdefault(int(addr, 16), name)
    return out


def function_start(addr, starts):
    """The start of the guest function that holds `addr`: a hooked function's own first address is the hook's, so the profiler
    knows it from the second instruction on (0x0034dc84 for 0x0034dc80)."""
    i = bisect.bisect_right(starts, addr) - 1
    return starts[i] if i >= 0 else addr


def guest_starts():
    """Every guest function start (game/sa/functions.csv)."""
    with open(os.path.join(sa_paths.ROOT, "game", "sa", "functions.csv"), encoding="utf-8") as fh:
        return sorted({int(m.group(0), 16) for m in (re.search(r"0x[0-9A-Fa-f]+", line) for line in fh) if m})


class HostSymbols:
    """offset in the executable -> function name, by `nm` (macOS)."""

    def __init__(self, exe):
        self.starts, self.names, self.end = [], [], None
        if not exe:
            return
        text = subprocess.run(["nm", "-n", "--defined-only", "-C", exe], capture_output=True, text=True, errors="replace").stdout
        base = 0x100000000
        for line in text.splitlines():
            part = line.split(" ", 2)
            if len(part) == 3 and part[1] in "tT":
                self.starts.append(int(part[0], 16) - base)
                self.names.append(part[2])
        # where the code ends: behind it are only the jumps into system libraries
        load = subprocess.run(["otool", "-l", exe], capture_output=True, text=True, errors="replace").stdout if self.starts else ""
        text = re.search(r"sectname __text\n\s*segname __TEXT\n\s*addr (0x[0-9a-f]+)\n\s*size (0x[0-9a-f]+)", load)
        self.end = int(text.group(1), 16) + int(text.group(2), 16) - base if text else None

    def name(self, offset):
        if self.end is not None and offset >= self.end:
            return "(a call into a system library)" if offset < self.end + 0x100000 else NOT_CODE
        i = bisect.bisect_right(self.starts, offset) - 1
        return self.names[i] if i >= 0 else "@%x" % offset


def class_counts(stacks, frame_class):
    """(with, own, self) of --classes for [(samples, frames)]; frame_class: a frame's class, None for host code and functions without a name."""
    within, owned, itself = collections.Counter(), collections.Counter(), collections.Counter()
    for n, frames in stacks:
        classes = [frame_class(f) for f in frames]
        for c in set(classes) - {None}:
            within[c] += n
        owned[next((c for c in reversed(classes) if c), "(no name on the stack)")] += n
        if classes and classes[-1]:
            itself[classes[-1]] += n
    return within, owned, itself


def call_tree(stacks, wanted):
    """The calls below the outermost frame that `wanted` accepts, as nested [samples, {frame: node}]."""
    root = [0, {}]
    for n, frames in stacks:
        first = next((i for i, f in enumerate(frames) if wanted(f)), None)
        if first is None:
            continue
        node = root
        node[0] += n
        for f in frames[first + 1:]:
            node = node[1].setdefault(f, [0, {}])
            node[0] += n
    return root


def read_stacks(path, first, last):
    """[(samples, [frames, outermost first])], total samples."""
    stacks, total, use = [], 0, False
    with open(path, encoding="utf-8", errors="replace") as fh:
        for line in fh:
            if line.startswith("window "):
                part = line.split()
                use = first <= float(part[1]) <= last
                total += int(part[3]) if use else 0
            elif use:
                n, _, frames = line.rstrip("\n").partition(" ")
                stacks.append((int(n), frames.split(";")))
    return stacks, total


def subsystem_of(frames, by_addr, by_prefix):
    for f in reversed(frames):
        if f in by_addr:
            return by_addr[f]
        if not f.startswith("0x"):
            for prefix, name in by_prefix:
                if prefix in f:
                    return name
    return "(outside the list)"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("stacks")
    ap.add_argument("--exe", help="the executable the file came from (macOS: names its functions)")
    ap.add_argument("--from", dest="first", type=float, default=0.0)
    ap.add_argument("--to", dest="last", type=float, default=1e9)
    ap.add_argument("--top", type=int, default=45)
    ap.add_argument("--under")
    ap.add_argument("--callers")
    ap.add_argument("--tree")
    ap.add_argument("--min", dest="least", type=float, default=0.7, help="--tree: smallest share shown, in percent of the thread")
    ap.add_argument("--depth", type=int, default=7, help="--tree: levels shown")
    ap.add_argument("--classes", action="store_true")
    ap.add_argument("--class", dest="cls")
    ap.add_argument("--fps", type=float, help="frame rate of the span: shares in ms of a frame too")
    a = ap.parse_args()
    stacks, total = read_stacks(a.stacks, a.first, a.last)
    if not total:
        sys.exit("INCOMPLETE: no samples in %s for this span" % a.stacks)
    host = HostSymbols(a.exe)
    names, starts = guest_names(), guest_starts()
    cache = {}

    def resolve(f):
        if f not in cache:
            g = re.match(r"(?:.*::)?(?:fn|fast)_([0-9A-F]{8})(?:_0x|\b)", f)
            if g:
                cache[f] = "0x%08x" % int(g.group(1), 16)
            elif f.startswith("@") and host.starts:
                n = host.name(int(f[1:], 16))
                g = re.match(r"(?:.*::)?(?:fn|fast)_([0-9A-F]{8})(?:_0x|\b)", n)
                cache[f] = "0x%08x" % int(g.group(1), 16) if g else re.sub(r"\(anonymous namespace\)::", "", n).split("(")[0]
            elif re.fullmatch(r"0x[0-9a-f]{8}", f):
                cache[f] = "0x%08x" % function_start(int(f, 16), starts)
            else:
                cache[f] = f
        return cache[f]

    def label(f):
        return "%s %s" % (f, names.get(int(f, 16), "")) if re.fullmatch(r"0x[0-9a-f]{8}", f) else f

    stacks = [(n, [r for r in map(resolve, frames) if r != NOT_CODE and not PASS_ON.search(r)]) for n, frames in stacks]

    def share(n):
        return "%5.1f%%" % (100.0 * n / total) + ("  %6.3f ms" % (1000.0 / a.fps * n / total) if a.fps else "")

    def table(title, counts, top=a.top):
        print("\n%s" % title)
        for key, n in counts.most_common(top):
            print("  %s  %s" % (share(n), label(key)[:150]))

    def wanted(f, what):
        return f == "0x%08x" % int(what, 16) if what.startswith("0x") else what in label(f)

    def frame_class(f):
        name = names.get(int(f, 16)) if re.fullmatch(r"0x[0-9a-f]{8}", f) else None
        return class_of(name) if name else None

    print("%d samples" % total)
    if a.classes:
        within, owned, itself = class_counts(stacks, frame_class)
        print("\nby class:   with       own      self")
        for c, n in sorted(within.items(), key=lambda kv: -owned[kv[0]])[:a.top]:
            print("  %s  %s  %s  %s" % (share(n), share(owned[c]), share(itself[c]), c))
        print("  without a named function: %s" % share(owned["(no name on the stack)"]))
        return
    if a.cls:
        doors = collections.Counter()
        for n, frames in stacks:
            door = next((f for f in frames if (frame_class(f) or "").startswith(a.cls)), None)
            if door:
                doors[door] += n
        print("%s: %s inclusive" % (a.cls, share(sum(doors.values()))))
        table("entered through:", doors)
        return
    if a.tree:
        def show(node, depth):
            for f, below in sorted(node[1].items(), key=lambda kv: -kv[1][0]):
                if 100.0 * below[0] / total >= a.least and depth <= a.depth:
                    print("%s  %s%s" % (share(below[0]), "  " * depth, label(f)[:120]))
                    show(below, depth + 1)
        root = call_tree(stacks, lambda f: wanted(f, a.tree))
        print("%s  %s" % (share(root[0]), a.tree))
        show(root, 1)
        return
    if a.under or a.callers:
        counts, subs = collections.Counter(), 0
        for n, frames in stacks:
            hit = [i for i, f in enumerate(frames) if wanted(f, a.under or a.callers)]
            if not hit:
                continue
            subs += n
            if a.under:
                counts[frames[hit[0] + 1] if hit[0] + 1 < len(frames) else "(itself)"] += n
            else:
                counts[" < ".join(label(f).strip() for f in frames[max(0, hit[-1] - 4):hit[-1]][::-1])] += n
        print("%s: %s inclusive" % (a.under or a.callers, share(subs)))
        table("called by it:" if a.under else "called from:", counts)
        return
    by_addr, by_prefix = {}, []
    for name, functions in SUBSYSTEMS:
        for f in functions:
            if isinstance(f, int):
                by_addr["0x%08x" % f] = name
            else:
                by_prefix.append((f, name))
    by, inclusive, own = collections.Counter(), collections.Counter(), collections.Counter()
    for n, frames in stacks:
        by[subsystem_of(frames, by_addr, by_prefix)] += n
        own[frames[-1]] += n
        for f in set(frames):
            inclusive[f] += n
    table("by subsystem (each sample once):", by, 100)
    table("inclusive:", inclusive)
    table("self:", own)


if __name__ == "__main__":
    main()
