#!/usr/bin/env python3
"""Hidden check of the first frame of the free aim (src/game/sa_controls.cpp AIMSTART, `aimstart` / SA_AIM_START_HOLD).

    python3 tools/aimstart_check.py --exe build/sa --iso ISO --data DIR [--shots DIR] [--tries 3]

Starts the game hidden from the outside test save, gives CJ a pistol, free aim on (controls.auto_lock 0). Each try: CJ walks
to the side of the view (D or A held: he faces 90 degrees away from the camera, which the mouse holds), then the aim button
goes down. The camera trace
(`camtrace`, the matrix each game frame is drawn with) around that moment is read: a flash is one or two frames whose view
turns far away (more than 25 degrees) and comes back the next frame, or a frame tilted (Up more than 2 degrees off level). The tries run with `aimstart 0` (the old behaviour: the
flash expected) and then `aimstart 1` (no flash allowed). With --shots, one try of each also saves the presented frames around
the aim button (`bugshot`: 24 before, 24 after, at --cap 60 fps) into DIR/off and DIR/on (never put them in git).
Exits non-zero when `aimstart 1` shows a flash, or when no aim start was traced.
"""
import csv
import math
import os
import shutil
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402  the hidden run (tools/gamectl.py)

FLASH_DEG = 25.0  # a frame this far from both neighbours' view ...
BACK_DEG = 12.0   # ... whose neighbours are this close to each other: out and back
ROLL_DEG = 2.0    # a tilt of the view (Up away from level) this large near the aim start is a fault too


def roll(r):
    """Degrees between the frame's Up and the level Up for its forward (the aim and follow cameras have no roll)."""
    f = (r["fwd_x"], r["fwd_y"], r["fwd_z"])
    level = (-f[0] * f[2], -f[1] * f[2], 1.0 - f[2] * f[2])
    return angle((r["up_x"], r["up_y"], r["up_z"]), level)


def angle(a, b):
    d = sum(x * y for x, y in zip(a, b))
    la = math.sqrt(sum(x * x for x in a))
    lb = math.sqrt(sum(x * x for x in b))
    return math.degrees(math.acos(max(-1.0, min(1.0, d / max(la * lb, 1e-9)))))


def read_trace(path):
    with open(path, newline="") as f:
        return [{k: float(v) for k, v in r.items()} for r in csv.DictReader(f)]


def aim_flash(rows):
    """The aim start in a trace: (index of the first aim-camera frame, [(frame, mode, deg from previous)], flash frames)."""
    start = next((i for i in range(1, len(rows)) if int(rows[i]["mode"]) in (53, 55) and int(rows[i - 1]["mode"]) not in (53, 55)), None)
    if start is None:
        return None, [], []
    fwd = [(r["fwd_x"], r["fwd_y"], r["fwd_z"]) for r in rows]
    lo, hi = max(1, start - 3), min(len(rows) - 1, start + 8)
    steps = [(int(rows[i]["frame"]), int(rows[i]["mode"]), angle(fwd[i - 1], fwd[i]), roll(rows[i])) for i in range(lo, hi + 1)]
    flashes = []
    for i in range(max(1, start - 1), min(len(rows) - 2, start + 3) + 1):
        # one frame out (i), or two (i, i + 1), and back
        for n in (1, 2):
            if i + n >= len(rows):
                continue
            if all(angle(fwd[i - 1], fwd[j]) > FLASH_DEG and angle(fwd[j], fwd[i + n]) > FLASH_DEG for j in range(i, i + n)) and \
                    angle(fwd[i - 1], fwd[i + n]) < BACK_DEG:
                flashes.append((int(rows[i]["frame"]), n, angle(fwd[i - 1], fwd[i])))
    for i in range(max(0, start - 1), min(len(rows), start + 4)):
        if roll(rows[i]) > ROLL_DEG:
            flashes.append((int(rows[i]["frame"]), 0, roll(rows[i])))  # n = 0: a tilted frame
    return start, steps, flashes


def main():
    ap = gamectl.hidden_parser(__doc__, 47975, keep=True, save="outside")
    ap.add_argument("--shots", help="keep the presented frames of one try per state here (DIR/off, DIR/on)")
    ap.add_argument("--tries", type=int, default=3)
    ap.add_argument("--cap", type=int, default=60, help="the frame cap (60: the bugshot ring of 24 frames before the press holds 0.4 s)")
    a = ap.parse_args()

    g = gamectl.HiddenGame(a.exe, a.iso, a.data, a.port, keep=a.keep, prefix="aimstart_check_", save=a.save,
                           env={"PS2X_CAPTURE_SIZE": "960x672", "SA_CAMTRACE": "hook", "SA_BUGSHOT_WIDTH": "640",
                                "SA_CTRL_LOG": "1"},
                           unset=("SA_AUTO_LOCK", "SA_FREEAIM", "SA_AIM_START_HOLD", "SA_CAM_EXACT", "SA_MOUSELOOK"),
                           skip=("mods*", "recordings", "backups"), stop="kill")
    c = g.send
    results = {}
    with g:
        g.boot(600.0)
        for cmd in ("trainer god 1", "trainer weather 1", "trainer time 12 0 freeze", "trainer weapon 22 500",
                    "setting controls.auto_lock 0", "setting controls.aim_mode 0", "setting display.frame_cap %d" % a.cap,
                    "setting bugshot.before 24"):
            print("  %s -> %s" % (cmd, c(cmd)[:80]), flush=True)
        time.sleep(2.0)
        for state in (0, 1):
            print("aimstart %d -> %s" % (state, c("aimstart %d" % state)), flush=True)
            results[state] = []
            for t in range(a.tries):
                c("mouse 0 0 3000")  # the mouse is in use: it holds the camera
                sign = 1 if t % 2 == 0 else -1
                walk = "D" if sign > 0 else "A"
                c("key %s down" % walk)
                time.sleep(1.5)
                trace = os.path.join(g.work, "trace_%d_%d.csv" % (state, t))
                c("camtrace start " + trace)
                time.sleep(0.4)
                c("key MouseRight down")
                shot = None
                if a.shots and t == 0:
                    time.sleep(0.1)  # the aim start falls in the frames kept from before the press
                    shot = c("bugshot", 120.0)
                time.sleep(1.2)
                c("camtrace stop")
                c("key MouseRight up")
                c("key %s up" % walk)
                time.sleep(1.5)
                rows = read_trace(trace)
                start, steps, flashes = aim_flash(rows)
                results[state].append((start, flashes))
                print("  try %d (%s side): %d frames traced, aim start %s, flash %s" % (
                    t, "right" if sign > 0 else "left", len(rows), "frame %d" % int(rows[start]["frame"]) if start is not None else "NOT FOUND",
                    ["frame %d %s %.1f deg" % (f[0], "x%d" % f[1] if f[1] else "tilted", f[2]) for f in flashes] or "none"), flush=True)
                for fr, mode, deg, rl in steps:
                    print("     frame %5d mode %2d turned %6.1f deg from the frame before, roll %4.1f" % (fr, mode, deg, rl))
                if shot:
                    print("   bugshot: " + shot[:200], flush=True)
                    parts = shot.split()
                    if len(parts) > 1 and parts[0] == "ok" and os.path.isdir(parts[1]):
                        dest = os.path.join(a.shots, "on" if state else "off")
                        shutil.rmtree(dest, ignore_errors=True)
                        shutil.copytree(parts[1], dest)
                        shutil.copy(trace, os.path.join(dest, "camtrace.csv"))
                        print("   kept in " + dest, flush=True)
            print("  " + c("aimstart"), flush=True)
    off, on = results.get(0, []), results.get(1, [])
    traced = all(s is not None for s, _ in off + on) and off and on
    off_flash = sum(1 for _, f in off if f)
    on_flash = sum(1 for _, f in on if f)
    print("aimstart 0 (old): %d of %d tries flashed; aimstart 1 (fix): %d of %d" % (off_flash, len(off), on_flash, len(on)))
    if not traced:
        print("INCOMPLETE: an aim start was not found in every trace")
        return 3
    if on_flash:
        print("FAIL: a flash with the fix on")
        return 1
    print("ok: no flash with the fix on" + ("" if off_flash else " (the old behaviour did not flash in this run either: no proof)"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
