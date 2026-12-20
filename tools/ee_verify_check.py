#!/usr/bin/env python3
"""Are the C++ versions of game functions the same as the game's own code, bit for bit? (docs/PERFORMANCE.md "What a native version
leaves behind".) A hidden game runs with SA_EE_VERIFY=1: every call runs both versions and compares the result, from time to time with
all of memory. It goes through 11 scenes: on foot in two cities, a fight, a car, a motorcycle, a boat, a plane, a shop, a casino, night,
rain. PS2X_IOP_RPC_ASYNC=0: the sound driver's replies else arrive from another thread in the middle of a comparison.
While it compares, the game's own result is the one that stays, so a difference outside the compared bytes goes unseen. A second game
therefore plays without the comparison, the C++ versions on and off in turn: what is drawn has to be the same.

    python3 tools/ee_verify_check.py --exe build/sa --iso game.iso --data build/play/data      (Windows: --exe build/sa.exe)

About 5 minutes. Exit 0: no difference; 1: a difference (its lines are printed) or a piece that never ran; 2: the game did not start or
ended. --seconds: how long each scene is played (default 8)."""
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402

# (name, commands, the key held while it is played)
SCENES = [
    ("san fierro, on foot", ["trainer tp -2026 158 29"], ""),
    ("los santos, on foot", ["trainer tp 2488.5 -1666 14"], "W"),
    ("fight", ["trainer weapon 31 500", "trainer wanted 4"], "W"),
    ("car", ["trainer tp 1500 -1600 14", "trainer veh 411 drive"], "W"),
    ("motorcycle, desert", ["trainer tp 600 1200 12", "trainer veh 522 drive"], "W"),
    ("boat", ["trainer tp -1480 700 1", "trainer veh 446 drive"], "W"),
    ("plane", ["trainer tp 1480 1500 40", "trainer veh 513 drive"], "W"),
    ("shop", ["trainer tp -26.7 -55.7 1003.6 6"], ""),
    ("casino", ["trainer tp 2233.9 1710.7 1012 1"], ""),
    ("las venturas, night", ["trainer tp 2028 1343 11 0", "trainer time 23 0 freeze"], "W"),
    ("country, rain", ["trainer tp 0 -300 5 0", "trainer weather 8"], "W"),
]
# the checks that every tour has to reach (sa_ee_native.cpp, sa_ee_scene.cpp: the names of their Check)
PIECES = ["matrix product", "sphere vs triangles", "point by matrix", "point by place", "on screen", "occluded", "frames", "packet room", "anim node", "anim blend", "particles moved", "particles drawn"]


def counts(reply):
    """`natives check`'s reply: {piece: (runs, with all memory, differed)}."""
    return {name: tuple(map(int, n)) for name, *n in re.findall(r"\| ([^:|]+): (\d+) runs, (\d+) whole, (\d+) differed", reply)}


# what is drawn from the game's draw list, in `perf`: the 2D and effect packets, and the models
DRAWN = ("gs_draws", "gs_verts", "gs_path2", "draws", "verts")


def drawn_alike(a, check):
    """A game without the comparison: the counts of DRAWN with the C++ versions on and off, in turn."""
    with gamectl.HiddenGame(a.exe, a.iso, a.data, a.port, env=dict(gamectl.PERF_ENV, **{"SA_ANIM_NODE_NATIVE": "1", "SA_ANIM_BLEND_NATIVE": "1", "SA_PARTICLES_NATIVE": "1"}), save=a.save, keep=a.keep, prefix="ee_verify_") as g:
        g.boot()
        for command in ("trainer god 1", "trainer weather 1", "trainer time 12 0 freeze"):
            g.send(command)
        for name, commands, _ in (SCENES[1], SCENES[0]):
            g.send("natives all off")
            for command in commands:
                g.send(command)
            time.sleep(8)
            got = {"on": [], "off": []}
            for state in ("off", "on") * 3:
                g.send("natives all " + state)
                time.sleep(3)
                got[state].append({k: float(v) for k, v in g.perf().items() if k in DRAWN})
            for key in DRAWN:
                on, off = (sorted(sample[key] for sample in got[state])[1] for state in ("on", "off"))
                check(abs(on - off) <= 0.25 * max(on, off), "%s, drawn (%s): %g with the C++ versions, %g with the game's" % (name, key, on, off))


def main():
    ap = gamectl.hidden_parser(__doc__, 47655, keep=True, save="outside")
    ap.add_argument("--seconds", type=float, default=8.0)
    a = ap.parse_args()
    env = dict(gamectl.PERF_ENV, SA_EE_VERIFY="1", PS2X_IOP_RPC_ASYNC="0", SA_ANIM_NODE_NATIVE="1", SA_ANIM_BLEND_NATIVE="1", SA_PARTICLES_NATIVE="1")  # off by default
    check, seen, status = gamectl.Checks(), {}, ""
    try:
        with gamectl.HiddenGame(a.exe, a.iso, a.data, a.port, env=env, save=a.save, keep=a.keep, prefix="ee_verify_") as g:
            g.boot()
            for command in ("trainer god 1", "trainer weather 1", "trainer time 12 0 freeze"):
                g.send(command)
            for name, commands, key in SCENES:
                for command in commands:
                    g.send(command)
                time.sleep(4)
                if key:
                    g.send("key %s down" % key)
                time.sleep(a.seconds)
                if key:
                    g.send("key %s up" % key)
                reply = g.send("natives check")
                if not reply.startswith("ok"):
                    print("error: the game says: " + reply)
                    return 2
                before, seen = seen, counts(reply)
                new = sum(n[2] for n in seen.values()) - sum(n[2] for n in before.values())
                check(new == 0, "%s: %d calls compared, %d differed" % (name, sum(n[0] for n in seen.values()) - sum(n[0] for n in before.values()), new))
                status = g.send("natives status")  # per piece: installed, entered, in C++; where the animation pieces gave up
            if check.fails:
                with open(g.log_path, encoding="utf-8", errors="replace") as fh:
                    lines = [line.rstrip() for line in fh if "[sa-eeverify]" in line and "differs" in line]
                print("\n".join(lines[:40]))
        drawn_alike(a, check)
    except OSError as e:
        print("error: the game ended or did not answer: %s" % e)
        return 2
    for piece in PIECES:
        runs, whole, differed = seen.pop(piece, (0, 0, 0))
        check(runs > 0 and differed == 0, "%-20s %9d calls, %5d with all memory, %d differed" % (piece, runs, whole, differed))
        if runs == 0:  # a piece that never ran: the game says whether its hook is in, whether the game called it and where the C++ version gave up
            print("   natives status: " + status)
    for piece, (runs, whole, differed) in seen.items():
        check(differed == 0, "%-20s %9d calls, %5d with all memory, %d differed" % (piece, runs, whole, differed))
    print("ee_verify_check: " + ("FAILED (%d)" % len(check.fails) if check.fails else "ok, no difference"))
    return 1 if check.fails else 0


if __name__ == "__main__":
    sys.exit(main())
