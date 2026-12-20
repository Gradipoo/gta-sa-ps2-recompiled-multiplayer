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
--car runs the drive-by instead: CJ in a standing car with an SMG, the mouse orbits the vehicle camera to the side (90 and
-90 degrees from the car's front, held: `carcam 0`), the aim button goes down, the mouse turns a little while aiming, the aim
button comes up. The same flash test runs over every frame from before the button to after the release. Then the zoom: the mouse
rests while the aim goes down and up in a car and on a motorbike, standing and at speed, looking ahead and to the side; the camera must
keep its distance and height from the vehicle and its field of view for 1.6 s from the press and from the release (`caraim keep 0`, the
old behaviour, then `caraim keep 1`). --car zoom: only that part.
--still: the updates after the first one. CJ stands, the mouse turns the view 180 or 90 degrees off his front, rests, and the aim
button goes down and up again with a pistol and a rifle; the mouse does not move, so the view must keep its heading and pitch and
the camera may only glide once to the aim's place. `shake` measures what does not (degrees, centimetres). `--still S`: how long
the mouse rests before the press (controls.camera_centre gives the view back to the game after 0.7 s), --set K=V a setting.
--still runs with `aimease 0` (the old cuts) and then `aimease 1`. Exits non-zero when the fix on shows a flash / shake, or when no aim start was traced.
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
JUMP_CM = 3.0      # --still: a lone step of the camera, or a way back, larger than this is a shake
ZOOM_CM = {False: 15.0, True: 60.0}  # --car: the camera's distance / height from the vehicle may change this much (standing, at speed: that camera follows the speed)
ZOOM_JUMP_CM = {False: 3.0, True: 10.0}  # ... and this much in one frame that its neighbours do not share
ZOOM_FOV = {False: 0.5, True: 3.0}  # ... and the field of view this many degrees
OPEN_PLACE = "1700 -2494 13.6 0"  # --still: the airport's runway, nothing near the camera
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


def back_and_forth(values):
    """How far a quantity goes back on its way from the first value to the last (0: one monotone movement)."""
    sign = 1.0 if values[-1] >= values[0] else -1.0
    best, back = sign * values[0], 0.0
    for v in values:
        best = max(best, sign * v)
        back = max(back, best - sign * v)
    return back


def shake(rows, start, secs=1.0):
    """The still view round an aim start (or release) at row `start`: the largest turn away from the view before it, the largest
    turn of one frame that its neighbours do not share (degrees), how far the camera's place goes back on its way to where it ends along / across the view and up,
    its largest step beyond both neighbours' (centimetres), seen from CJ; the field of view's largest such step and its back and forth
(degrees)."""
    v = lambda r: (r["fwd_x"], r["fwd_y"], r["fwd_z"])
    lo = max(1, start - 2)
    hi = next((i for i in range(start, len(rows)) if rows[i]["host_ms"] > rows[start]["host_ms"] + secs * 1000.0), len(rows) - 1)
    part = rows[lo - 1:hi + 1]
    f = v(part[0])
    h = math.hypot(f[0], f[1]) or 1.0
    ahead, side = (f[0] / h, f[1] / h), (f[1] / h, -f[0] / h)
    place = [tuple(sum((r["cam_" + k] - r["ply_" + k]) * x for k, x in zip("xyz", way)) for way in ((*ahead, 0), (*side, 0), (0, 0, 1))) for r in part]
    step = [math.dist(a, b) for a, b in zip(place, place[1:])]
    zoom = [abs(b["fov"] - a["fov"]) for a, b in zip(part, part[1:])]
    ms = [max(1.0, b["host_ms"] - a["host_ms"]) for a, b in zip(part, part[1:])]
    # a step larger than the neighbours' speed explains (a longer frame may move more)
    lone = lambda n: max([0.0] + [n[i] - ms[i] * max(n[i - 1] / ms[i - 1], n[i + 1] / ms[i + 1]) for i in range(1, len(n) - 1)])
    return {"turn": max(angle(f, v(r)) for r in part), "turn1": lone([angle(v(a), v(b)) for a, b in zip(part, part[1:])]),
            "back": [100.0 * back_and_forth([p[k] for p in place]) for k in range(3)],
            "jump": 100.0 * lone(step), "zoom": lone(zoom),
            "way": 100.0 * math.dist(place[0], place[-1]), "fov": back_and_forth([r["fov"] for r in part])}


def shakes(k, off, what):
    """Is it a shake? None: not traced. A lone step always is. A way back or a turned view only on the press: after letting go the
    game has its camera again (controls.camera_centre swings it behind CJ after 0.7 s), and a running CJ comes to a stop under it."""
    if not k:
        return None
    return k["turn1"] > 1.0 or k["jump"] > JUMP_CM or k["zoom"] > 1.0 or (
        what == "down" and (k["turn"] > 0.5 or k["fov"] > 0.5 or (off != "run" and max(k["back"]) > JUMP_CM)))


def aim_trace(g, a, name, mode, hold, after, let_go, aim=True):
    """The aim button down for `hold` s and up, traced: (rows, the first row of aim camera `mode`, the first one after it); None: not found.
    `let_go` key comes up at the end; aim False: the trace alone."""
    c = g.send
    trace = os.path.join(g.work, name + ".csv")
    c("camtrace start " + trace)
    time.sleep(0.15)
    if aim:
        c("key MouseRight down")
    time.sleep(hold)
    c("key MouseRight up")
    time.sleep(after)
    c("camtrace stop")
    c("key %s up" % let_go)
    if a.shots:
        os.makedirs(a.shots, exist_ok=True)
        shutil.copy(trace, a.shots)
    rows = read_trace(trace)
    aim = [int(r["mode"]) == mode for r in rows]
    down = next((i for i in range(1, len(rows)) if aim[i] and not aim[i - 1]), None)
    return rows, down, next((i for i in range((down or 0) + 1, len(rows)) if not aim[i] and aim[i - 1]), None)


def old_and_fix(g, a, command, tries, word):
    """`tries` with `command` 0 (the old behaviour) and 1 (the fix); the exit code."""
    results = {}
    for state in (0, 1):
        print("%s %d -> %s" % (command, state, g.send("%s %d" % (command, state))), flush=True)
        results[state] = tries(g, a, state)
        print("  " + g.send(command.split()[0]), flush=True)
    off, on = results[0], results[1]
    print("%s 0 (old): %d of %d %s; %s 1 (fix): %d of %d" % (command, off.count(True), len(off), word, command, on.count(True), len(on)))
    if None in off + on:
        print("INCOMPLETE: an aim start or release was not found in every trace")
        return 3
    print("FAIL: tries that %s with the fix on" % word if True in on else "ok: none with the fix on")
    return 1 if True in on else 0


def still_tries(g, a, state):
    """CJ stands, the view is turned away from his front, the aim goes down and up: the shakes of each try."""
    c, out = g.send, []
    for name, weapon in (("pistol", 22), ("rifle", 31)):
        c("trainer weapon %d 500" % weapon)
        time.sleep(1.5)
        for off in (180, 90, "run"):  # run: he runs towards the camera
            for t in range(a.tries):
                c("trainer tp %s" % OPEN_PLACE)  # (he ran into walls, and those move the camera too)
                time.sleep(1.5)
                c("mouse 0 0 3000")
                c("key %s down" % ("S" if off == "run" else "W"))  # W: he faces the view again
                time.sleep(1.2)
                if off != "run":
                    c("key W up")
                    time.sleep(1.2)
                    c("mouse rate %.1f 0 250" % ((1 if t % 2 == 0 else -1) * math.radians(off) / 0.0025 / 0.25))
                    time.sleep(0.25 + a.still)
                rows, down, up = aim_trace(g, a, "still_%s_%s_%d_%d" % (name, off, state, t), 53, 1.5, 1.2, "S")
                for what, at in (("down", down), ("up", up)):
                    k = shake(rows, at) if at else None
                    bad = shakes(k, off, what)
                    out.append(bad)
                    print("  %s %3s %-4s %s" % (name, off, what, "NOT FOUND" if not k else
                          "view off %.2f deg, in one frame %.2f; place %.1f cm, back %s cm, jump %.1f cm; fov jump %.1f, back %.2f%s" % (
                              k["turn"], k["turn1"], k["way"], "/".join("%.1f" % b for b in k["back"]), k["jump"],
                              k["zoom"], k["fov"], "  SHAKES" if bad else "")), flush=True)
    return out


def all_flashes(rows):
    """Every one or two frames that turn far from the view before them and come back, over the whole trace."""
    fwd = [(r["fwd_x"], r["fwd_y"], r["fwd_z"]) for r in rows]
    out = []
    for i in range(1, len(rows) - 2):
        for n in (1, 2):
            if i + n < len(rows) and angle(fwd[i - 1], fwd[i + n]) < BACK_DEG and \
                    all(angle(fwd[i - 1], fwd[j]) > FLASH_DEG and angle(fwd[j], fwd[i + n]) > FLASH_DEG for j in range(i, i + n)):
                out.append((int(rows[i]["frame"]), n, angle(fwd[i - 1], fwd[i])))
                break
    return out


def car_tries(g, a, state):
    """The drive-by: (aim start index, flashes) of each try."""
    c, out = g.send, []
    for t in range(a.tries):
        sign = 1 if t % 2 == 0 else -1
        c("carcam 200")  # behind the car again
        c("mouse 0 0 60")
        time.sleep(3.0)
        c("carcam 0")  # the mouse holds the vehicle camera
        c("mouse %.2f 0 30" % (sign * math.radians(90) / 0.0025 / 30.0))
        time.sleep(1.0)
        c("mouse 0 0 3000")
        time.sleep(0.4)
        trace = os.path.join(g.work, "trace_car_%d_%d.csv" % (state, t))
        c("camtrace start " + trace)
        time.sleep(0.4)
        c("key MouseRight down")
        shot = None
        if a.shots and t == 0:
            time.sleep(0.1)
            shot = c("bugshot", 120.0)
        time.sleep(1.0)
        c("mouse %.2f 0 30" % (sign * 4.0))
        time.sleep(1.0)
        c("mouse 0 0 3000")
        c("key MouseRight up")
        time.sleep(1.5)
        c("camtrace stop")
        keep_frames(a, state, shot, trace)
        if a.shots:
            os.makedirs(a.shots, exist_ok=True)
            shutil.copy(trace, os.path.join(a.shots, os.path.basename(trace)))
        rows = read_trace(trace)
        start, steps, flashes = aim_flash(rows)
        flashes += [f for f in all_flashes(rows) if f not in flashes]
        out.append((start, flashes))
        print("  try %d (%s side): %d frames traced, aim start %s, flash %s" % (
            t, "+90" if sign > 0 else "-90", len(rows), "frame %d" % int(rows[start]["frame"]) if start is not None else "NOT FOUND",
            flash_texts(flashes)), flush=True)
        if start is not None:
            for i in range(max(1, start - 3), min(len(rows), start + 9)):
                v = lambda r: (r["fwd_x"], r["fwd_y"], r["fwd_z"])
                print("     frame %5d mode %2d heading %7.1f turned %6.1f deg" % (
                    int(rows[i]["frame"]), int(rows[i]["mode"]), math.degrees(math.atan2(rows[i]["fwd_y"], rows[i]["fwd_x"])),
                    angle(v(rows[i - 1]), v(rows[i]))), flush=True)
    return out


def zoom(rows, start, fov_at, secs=1.6):
    """What the camera does over an aim start / release at row `start`, seen from the vehicle: the largest change of its distance and
    height (centimetres), of the field of view past what the speed makes of it (`fov_at`) and of the view's pitch (degrees), the largest lone step, and how long the game glided (ms)."""
    ref = rows[start - 1]
    part = [r for r in rows[start - 1:] if r["host_ms"] <= rows[start]["host_ms"] + secs * 1000.0]
    place = [tuple(r["cam_" + k] - r["ply_" + k] for k in "xyz") for r in part]
    dist = [math.hypot(*p) for p in place]
    step = [math.dist(a, b) for a, b in zip(place, place[1:])]
    ms = [max(1.0, b["host_ms"] - a["host_ms"]) for a, b in zip(part, part[1:])]
    jump = max([0.0] + [step[i] - ms[i] * max(step[i - 1] / ms[i - 1] if i else 0.0, step[i + 1] / ms[i + 1]) for i in range(len(step) - 1)])
    pitch = [math.degrees(math.asin(max(-1.0, min(1.0, r["fwd_z"])))) for r in part]
    far = lambda v: max(v, key=lambda x: abs(x - v[0])) - v[0]
    return {"dist": 100.0 * far(dist), "was": dist[0], "height": 100.0 * far([p[2] for p in place]), "fov": far([r["fov"] - fov_at(r) for r in part]), "fov0": ref["fov"],
            "pitch": far(pitch), "jump": 100.0 * jump, "glide": part[-1]["host_ms"] - part[0]["host_ms"] if part[-1]["glide"] > 0 else
            max([0.0] + [r["host_ms"] - part[0]["host_ms"] for r in part if r["glide"] > 0]), "speed": 50.0 * math.hypot(ref["ply_vx"], ref["ply_vy"])}


def mount(g, model):
    """CJ on a new vehicle that faces along the runway, some metres ahead of where the last one is left."""
    c = g.send
    mount.n = getattr(mount, "n", -1) + 1
    c("mouse 0 0 60")
    c("trainer tp %d -2494 13.6" % (1440 + 12 * mount.n))
    time.sleep(3.0 if mount.n else 10.0)
    if gamectl.reply_fields(c("caraim"))["mode"] != "4":  # out of the last one
        c("key F down")
        time.sleep(0.3)
        c("key F up")
        time.sleep(3.0)
    c("mouse %.2f 0 30" % (float(gamectl.reply_fields(c("caraim"))["now"]) / 1000.0 / 0.0025 / 30.0))  # the view to the east, and he walks that way
    time.sleep(0.8)
    c("mouse 0 0 3000")
    c("key W down")
    time.sleep(1.2)
    c("key W up")
    c("trainer veh %d drive" % model, 60.0)
    time.sleep(3.0)
    c("trainer weapon 28 500")
    time.sleep(0.5)


plain = {}  # --car: (speed, field of view) along a drive without an aim


def fov_of(name, speed):
    """The field of view the driving camera has at that speed on such a drive (speeds up all the way)."""
    return min(plain[name], key=lambda p: abs(p[0] - speed))[1]


def zoom_tries(g, a, keep):
    """True for each aim start / release of the list below that zooms or jumps, None for one that was not traced."""
    c, out = g.send, []
    for name, model in (("car", 426), ("bike", 461)):
        c("trainer god 1")
        if name not in plain:  # the same drive without an aim: which field of view goes with which speed
            mount(g, model)
            c("key W down")
            time.sleep(4.0)
            rows = aim_trace(g, a, "zoom_%s_plain" % name, 55, 2.0, 3.0, "W", aim=False)[0]
            plain[name] = [(50.0 * math.hypot(r["ply_vx"], r["ply_vy"]), r["fov"]) for r in rows]
        for fast, side in ((False, 0), (False, 90), (True, 0), (True, 70)):
            if fast or not side:
                mount(g, model)
            c("carcam 2000")
            c("mouse 0 0 6000")
            if fast:
                c("key W down")
                time.sleep(4.5)
            else:
                time.sleep(2.0)
            if side:
                c("carcam 0")
                c("mouse %.2f 0 30" % (math.radians(side) / 0.0025 / 30.0))
                time.sleep(0.8)
                c("mouse 0 0 6000")
                time.sleep(0.3)
            rows, down, up = aim_trace(g, a, "zoom_%s_%s_%d_%d" % (name, "fast" if fast else "still", side, keep), 55, 1.8, 1.8, "W")
            for what, at in (("down", down), ("up", up)):
                k = zoom(rows, at, lambda r: fov_of(name, 50.0 * math.hypot(r["ply_vx"], r["ply_vy"])) if fast else 0.0) if at else None
                bad = None if not k else (max(abs(k["dist"]), abs(k["height"])) > ZOOM_CM[fast] or k["jump"] > ZOOM_JUMP_CM[fast] or
                                          abs(k["fov"]) > ZOOM_FOV[fast] or bool(all_flashes(rows)))
                out.append(bad)
                print("  %-4s %-5s side %2d %-4s %s" % (name, "speed" if fast else "still", side, what, "NOT FOUND" if not k else
                      "%.0f m/s: distance %.2f m %+.0f cm, height %+.0f cm, fov %.1f %+.1f, pitch %+.1f deg, jump %.1f cm, glide %.0f ms%s" % (
                          k["speed"], k["was"], k["dist"], k["height"], k["fov0"], k["fov"], k["pitch"], k["jump"], k["glide"], "  ZOOMS" if bad else "")), flush=True)
    return out


def flash_texts(flashes):
    return ["frame %d %s %.1f deg" % (f[0], "x%d" % f[1] if f[1] else "tilted", f[2]) for f in flashes] or "none"


def keep_frames(a, state, shot, trace):
    """The bugshot's frames and the trace, into --shots/on or /off."""
    if not shot:
        return
    print("   bugshot: " + shot[:200], flush=True)
    parts = shot.split()
    if len(parts) > 1 and parts[0] == "ok" and os.path.isdir(parts[1]):
        dest = os.path.join(a.shots, "on" if state else "off")
        shutil.rmtree(dest, ignore_errors=True)
        shutil.copytree(parts[1], dest)
        shutil.copy(trace, os.path.join(dest, "camtrace.csv"))
        print("   kept in " + dest, flush=True)


def still_main(g, a):
    print("  open place -> " + g.send("trainer tp " + OPEN_PLACE)[:80], flush=True)
    time.sleep(12.0)
    return old_and_fix(g, a, "aimease", still_tries, "shake")


def main():
    ap = gamectl.hidden_parser(__doc__, 47975, keep=True, save="outside")
    ap.add_argument("--shots", help="keep the presented frames of one try per state here (DIR/off, DIR/on)")
    ap.add_argument("--tries", type=int, default=3)
    ap.add_argument("--car", nargs="?", const="all", choices=("all", "zoom"), help="aim from a car (zoom: only the second part, the camera's place)")
    ap.add_argument("--still", nargs="?", type=float, const=0.3, help="CJ stands, his front 180 / 90 degrees off the view (seconds the mouse rests before the press)")
    ap.add_argument("--set", action="append", default=[], metavar="K=V", help="a setting for the run (repeatable)")
    ap.add_argument("--cap", type=int, default=60, help="the frame cap (60: the bugshot ring of 24 frames before the press holds 0.4 s)")
    a = ap.parse_args()

    g = gamectl.HiddenGame(a.exe, a.iso, a.data, a.port, keep=a.keep, prefix="aimstart_check_", save=a.save, ini_lines=[],
                           env={"PS2X_CAPTURE_SIZE": "960x672", "SA_CAMTRACE": "hook", "SA_BUGSHOT_WIDTH": "640",
                                "SA_CTRL_LOG": "1"},
                           unset=("SA_AUTO_LOCK", "SA_FREEAIM", "SA_AIM_START_HOLD", "SA_CAM_EXACT", "SA_MOUSELOOK"),
                           skip=("mods*", "recordings", "backups"), stop="kill")
    c = g.send
    results, zoomed = {}, 0
    with g:
        g.boot(600.0)
        for cmd in ("trainer god 1", "trainer weather 1", "trainer time 12 0 freeze", "trainer weapon 22 500",
                    "setting controls.auto_lock 0", "setting controls.aim_mode 0", "setting display.frame_cap %d" % a.cap,
                    "setting bugshot.before 24",
                    *("setting " + k.replace("=", " ", 1) for k in a.set)):
            print("  %s -> %s" % (cmd, c(cmd)[:80]), flush=True)
        if a.still is not None:
            return still_main(g, a)
        if a.car == "zoom":
            c("driveby on")
            return old_and_fix(g, a, "caraim keep", zoom_tries, "zoom")
        if a.car:
            c("caraim keep 0")  # the flash was the drive-by's own camera's
            for cmd in ("trainer tp 2495 -1668 14", "trainer veh 411 drive", "trainer weapon 28 500", "driveby on"):
                print("  %s -> %s" % (cmd, c(cmd)[:80]), flush=True)
                time.sleep(4.0)
        time.sleep(2.0)
        for state in (0, 1):
            print("aimstart %d -> %s" % (state, c("aimstart %d" % state)), flush=True)
            results[state] = car_tries(g, a, state) if a.car else []
            for t in range(0 if a.car else a.tries):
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
                    flash_texts(flashes)), flush=True)
                for fr, mode, deg, rl in steps:
                    print("     frame %5d mode %2d turned %6.1f deg from the frame before, roll %4.1f" % (fr, mode, deg, rl))
                keep_frames(a, state, shot, trace)
            print("  " + c("aimstart"), flush=True)
        if a.car:
            zoomed = old_and_fix(g, a, "caraim keep", zoom_tries, "zoom")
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
    if zoomed:
        return zoomed
    print("ok: no flash with the fix on" + ("" if off_flash else " (the old behaviour did not flash in this run either: no proof)"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
