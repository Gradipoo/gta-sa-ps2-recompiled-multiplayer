#!/usr/bin/env python3
"""Hidden check of the minimap in a plane: its horizon and height mark stay with it, its runway runs at the PS2's speed.

    python3 tools/radar_flight_check.py --exe build/sa --iso ISO --data DIR [--shots DIR]

Starts outside (test save), unlimited frame rate, picture 16:9, HUD at the screen edges. On foot, in a car and in a plane at eight roll
angles (its matrix set, the plane held in the air) it reads the classifier's log (`hud log`): every sprite and rectangle in the minimap's corner must belong to the minimap. The same
with `hud radarflying 0` in the plane must fail (the old rule, src/game/sa_hud.cpp flyingRadar). Then, over the Los Santos airport,
the steps per second of the light that runs along the runway (src/game/sa_timing_radar.cpp): 30, and more with `timing radar 0`. --shots keeps pictures of the corner (game pictures: never in git).
"""
import argparse
import math
import os
import re
import struct
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import gamectl  # noqa: E402

LINE = re.compile(r"\[sa-hud\] prog=a2f3 ztst=(\d) tme=(\d).* had3d=1 .*bbox=\((-?\d+),(-?\d+)\)-\((-?\d+),(-?\d+)\) .*el=(\S+)")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    gamectl.add_hidden_args(ap, 47981, keep=True, save="outside")
    ap.add_argument("--shots")
    a = ap.parse_args()
    check = gamectl.Checks("  ")
    g = gamectl.HiddenGame(a.exe, a.iso, a.data, a.port, env={"PS2X_CAPTURE_SIZE": "1280x720", "SA_TRAINER_DEBUG": "1"}, keep=a.keep,
                           prefix="radar_flight_", save=a.save, timeout=60.0,
                           ini_lines=["iso=" + a.iso, "display.frame_cap=0", "display.vsync=0", "display.aspect=169", "display.hud=2", "defaults.version=5"])
    c = g.send

    def shot(name):
        if a.shots:
            os.makedirs(a.shots, exist_ok=True)
            c("screenshot " + os.path.abspath(os.path.join(a.shots, name + ".png")))

    def corner(seconds=1.0):
        """What the classifier said about everything in the minimap's corner: (the minimap's, others as a sorted list)"""
        start = os.path.getsize(g.log_path)
        c("hud log 6000")
        time.sleep(seconds)
        c("hud log 0")
        with open(g.log_path, errors="replace") as f:
            f.seek(start)
            text = f.read()
        ours, others = 0, set()
        for m in LINE.finditer(text):
            x0, y0, x1, y1 = (int(m[i]) for i in range(3, 7))
            if x0 >= 5 and x1 <= 195 and y0 >= 318 and y1 <= 446:
                if m[7] == "radar":
                    ours += 1
                else:
                    others.add((x0, y0, x1, y1, m[7]))
        return ours, sorted(others)

    def states(tag):
        ours, others = corner()
        check(ours > 0 and not others, "%s: all in the corner is the minimap's (%d, others %s)" % (tag, ours, others[:6]))
        shot(tag)

    def steps(seconds=6.0):
        """steps of the runway's light a second"""
        c("timing radar reset")
        t0 = time.time()
        time.sleep(seconds)
        return int(re.search(r"moved=(\d+)", c("timing radar"))[1]) / (time.time() - t0)

    try:
        g.boot(900.0)
        c("trainer god 1")
        c("trainer weather 1")
        c("trainer time 12 0 freeze")
        c("trainer tp 1700 -2500 14")
        time.sleep(8)
        states("foot")
        print(c("trainer veh 411 drive", 60.0))
        time.sleep(3)
        c("key W down")
        time.sleep(3)
        states("car")
        c("key W up")
        plane = int(c("trainer veh 593 drive", 60.0).split()[2], 16)
        time.sleep(3)
        states("plane_ground")
        c("trainer tp 1400 -2500 500")
        time.sleep(2)

        def roll(degrees):  # heading north, the wings turned about the nose
            m = int(c("trainer peek 0x%X" % (plane + 0x14)).split()[1], 16)
            r = math.radians(degrees)
            for at, v in zip((0x00, 0x04, 0x08, 0x10, 0x14, 0x18, 0x20, 0x24, 0x28),
                             (math.cos(r), 0, -math.sin(r), 0, 1, 0, math.sin(r), 0, math.cos(r))):
                c("trainer poke 0x%X 0x%08X" % (m + at, struct.unpack("<I", struct.pack("<f", v))[0]))

        angles = (0, 20, 45, 70, 110, 160, 225, 315)
        for d in angles:
            roll(d)
            states("roll%03d" % d)
        c("hud radarflying 0")
        bad = []
        for d in angles:
            roll(d)
            bad.append(len(corner(0.5)[1]))
            shot("old%03d" % d)
        c("hud radarflying 1")
        check(all(n > 0 for n in bad) and max(bad) > 1, "the old rule takes the mark, and in a bank the horizon, off it (%s; the check can fail)" % bad)
        roll(0)
        c("trainer tp 1700 -2500 300")
        time.sleep(2)
        print("fps:", c("timing")[:200])
        for on in (1, 0):
            c("timing radar %d" % on)
            light = steps()
            print("  timing radar %d: the light %.1f steps a second" % (on, light))
            if on:
                check(27 <= light <= 31.5, "the light moves 30 times a second (%.1f)" % light)
            else:
                check(light > 45, "without the fix the light is faster (%.1f; the check can fail)" % light)
    finally:
        g.close()
    print("FAILED: %d" % len(check.fails) if check.fails else "all ok")
    return 1 if check.fails else 0


if __name__ == "__main__":
    sys.exit(main())
