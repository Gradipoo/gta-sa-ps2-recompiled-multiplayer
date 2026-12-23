#!/usr/bin/env python3
"""The names over the other players' heads (docs/MULTIPLAYER.md), measured in the pictures of two real hidden games.

    python3 tools/net_names_check.py --exe build/sa --iso GAME.iso --data EMPTY_FOLDER [--modes cap30 cap60 free interp] [--shots FOLDER] [--slow]

The other player wears a skin whose texture is one bright colour. For every picture in a row (`burst DIR N raw`) the place of the head and of
the name over it are read off and compared: standing, running past, with this player's camera turning, both running, in a car driving past.
"pictures ahead" says how many pictures the name is in front of the head (0: it belongs to the same moment). Needs numpy. Exits non-zero when
a name is not where the head is.
"""
import os
import re
import shutil
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402
import pngio  # noqa: E402
from net_play_check import together, waitFor  # noqa: E402

try:
    import numpy as np
except ImportError:
    sys.exit("error: numpy is needed to read the pictures (python3 -m pip install numpy)")

SPOT = (1520.0, -2593.0, 13.6)  # the airport's runway: flat, open, no traffic
WIDE, HIGH = 1280, 720
SKIN = "male01"
SECOND = (122, 206, 110)  # the second player's colour (kPlayerColours in src/game/sa_net.cpp)
MODES = {"cap30": (30, 0), "cap60": (60, 0), "free": (0, 0), "interp": (60, 1)}


def skinMod(folder):
    """A mod with that skin's texture in one colour nothing else in the picture has."""
    os.makedirs(folder)
    with open(os.path.join(folder, SKIN + ".png"), "wb") as f:
        f.write(pngio.encode(64, 64, (b"\0" + bytes((255, 0, 255)) * 64) * 64, colour=2))
    return folder


def look(picture, car):
    """(head x, body x, top y, name x, name y) in one picture, None without both"""
    r, g, b = (picture[..., k].astype(np.int16) for k in range(3))
    body = (r > 90) & (r * 10 > g * 15) & (b * 10 > g * 12) if car else (r > 70) & (b > 70) & (g * 2 < np.minimum(r, b))
    across = body.sum(0)
    if across.sum() < 60:
        return None
    xs = np.where(across > 0)[0]
    part = max(np.split(xs, np.where(np.diff(xs) > 6)[0] + 1), key=lambda p: across[p].sum())
    left, right = part[0], part[-1]
    if left < 3 or right > WIDE - 4 or not car and left < WIDE / 2 + 60 and right > WIDE / 2 - 60:  # cut off, or behind this player
        return None
    y, x = np.nonzero(body[:, left:right + 1])
    top, middle = y.min(), left + x.mean()
    if not car and y.max() - top < 78:  # further than 15 m away: the distance stands beside the name, which is then not over the middle
        return None
    head = left + x[y < top + max(3, 0.13 * (y.max() - top + 1))].mean()
    y0, x0 = max(0, top - 60), max(0, int(middle) - 140)
    box = picture[y0:max(1, top - 8), x0:min(WIDE, int(middle) + 140)].astype(np.int16)
    ink = (np.abs(box - SECOND) < 22).all(2)
    full = np.where(ink.sum(1) >= 3)[0]
    if not len(full):
        return None
    ink[full[0] + 14:] = False  # the name is the topmost: a striped ramp behind the head has its colour as well
    inked, lines = np.nonzero(ink.T)
    if len(inked) < 25:
        return None
    parts = [p for p in np.split(np.unique(inked), np.where(np.diff(np.unique(inked)) > 14)[0] + 1) if len(p) > 12]
    if not parts:
        return None
    letters = min(parts, key=lambda p: abs(x0 + (p[0] + p[-1]) / 2 - head))  # its two ends: what is behind the letters hides some of them
    return head, middle, top, x0 + (letters[0] + letters[-1]) / 2, y0 + np.median(lines)


def aheadBy(rows, base, to):
    """how the name moves against `to` (0 the head, 1 the body): pictures ahead, px beside it in each picture, the shaking in px, speed. base None:
    a car's name is over its middle, not the middle of its picture, and its picture turns as it drives by; what grows with the speed is what counts"""
    step, off, shake, which = [], [], [], []
    for i, (a, b, c) in enumerate(zip(rows, rows[1:], rows[2:])):
        if a and b and c:
            step.append((c[to] - a[to]) / 2)
            off.append(b[3] - b[to] - (base or 0.0))
            shake.append((c[3] - 2 * b[3] + a[3]) / 2 - (c[1] - 2 * b[1] + a[1]) / 2)
            which.append(i + 1)
    if len(step) < 15:
        return None
    step, off = np.array(step), np.array(off)
    if base is None:
        slope, rest = np.polyfit(step, off, 1)
        off = off - rest
    else:
        slope = (off * step).sum() / max(1e-9, (step ** 2).sum())
    return slope, np.abs(off), np.sqrt(np.mean(np.square(shake))), np.abs(step).mean(), which


def main():
    ap = gamectl.hidden_parser(__doc__, 47770, keep=True, save="outside")
    ap.add_argument("--net-port", type=int, default=47795, help="the UDP port of the hosting game, on 127.0.0.1 only")
    ap.add_argument("--modes", nargs="+", default=["cap30", "cap60", "free"], choices=MODES)
    ap.add_argument("--shots", help="a folder for pictures, also of each one whose name is not where it belongs")
    ap.add_argument("--slow", action="store_true", help="as on a computer that is too slow: the VBlanks end frames the game has not finished (SA_VBLANK_FALLBACK_MS=14)")
    a = ap.parse_args()
    if a.shots:
        a.shots = os.path.abspath(a.shots)
        os.makedirs(a.shots, exist_ok=True)
    check, games, work = gamectl.Checks(), [], tempfile.mkdtemp(prefix="net_names_")
    at, size = "127.0.0.1:%d" % a.net_port, "%dx%d" % (WIDE, HIGH)
    try:
        mod = skinMod(os.path.join(work, "onecolour"))
        for i in range(2):
            games.append(gamectl.HiddenGame(a.exe, a.iso, a.data, a.port + i, mods=[mod], keep=a.keep, save=a.save, prefix="net_names_%d_" % i,
                                            ini_lines=["display.vsync=0", "display.frame_interp=0", "display.frame_cap=60", "display.scale=0", "defaults.version=4"], ini_env=True,
                                            env={"SA_NET_HOST" if i == 0 else "SA_NET_JOIN": at, "SA_NET_PLAYERS": "2", "PS2X_HIDDEN_WINDOW": size, "PS2X_CAPTURE_SIZE": size, **({"SA_VBLANK_FALLBACK_MS": "14"} if a.slow and i == 0 else {})}))
        together(*[g.boot for g in games])
        me, he = games
        if not check(waitFor(lambda: all("players=3 " in g.send("net") for g in games), 40), "two games are in one session"):
            return 1
        he.send("trainer skin " + SKIN)
        for g in games:
            g.run("trainer weather 1", "trainer time 12 0 freeze", "trainer god on", "density 0 0")

        def place(g, ahead, left, heading):
            g.send("trainer tp %.1f %.1f %.1f" % (SPOT[0] + ahead, SPOT[1] + left, SPOT[2]))
            time.sleep(0.6)
            g.run("native 0173 1 %.1ff" % heading, "native 0373")  # SET_CHAR_HEADING of this player, SET_CAMERA_BEHIND_PLAYER

        def film(pictures, act=None, car=False):
            shutil.rmtree(os.path.join(work, "film"), ignore_errors=True)
            os.makedirs(os.path.join(work, "film"))
            me.send("overlaysync reset")
            me.send("burst %s %d raw" % (os.path.join(work, "film"), pictures))
            if act:
                act()
            listed = os.path.join(work, "film", "burst.txt")
            waitFor(lambda: os.path.exists(listed) and sum(1 for _ in open(listed)) >= pictures, 25, 0.1)
            time.sleep(0.3)
            return [look(p, car) for p in filmed()]

        def filmed():
            raw = np.memmap(os.path.join(work, "film", "frames.rgb"), np.uint8, "r")
            n = len(raw) // (WIDE * HIGH * 3)
            return raw[:n * WIDE * HIGH * 3].reshape(n, HIGH, WIDE, 3)

        def turn(rate):  # there, back past the middle, and to the middle again
            for speed, ms in ((rate, 500), (-rate, 1000), (rate, 500)):
                me.send("mouse rate %d 0 %d" % (speed, ms))
                time.sleep(ms / 1000.0)

        def hold(who, keys, down):
            for g in who:
                for k in keys:
                    g.send("key %s %s" % (k, "down" if down else "up"))

        def judge(what, rows, base, to=0, limit=10.0):
            got = aheadBy(rows, base, to)
            if not check(got is not None, "%s: the name and the player are in the pictures" % what):
                return
            ahead, off, shake, speed, which = got
            beside = [k for k, px in zip(which, off) if px > limit]
            lines = open(os.path.join(work, "film", "burst.txt")).read().splitlines()
            check(abs(ahead) < (0.6 if base is None else 0.35) and np.percentile(off, 95) < 0.8 * limit and not beside and shake < 1.5,
                  "%s: %+.2f pictures ahead, %.1f px beside it in 95 of 100 pictures, %.1f at most, %d over %.0f px, shaking %.1f px (%d pictures, %.1f px each)" % (
                      what, ahead, np.percentile(off, 95), off.max(), len(beside), limit, shake, len(off), speed))
            for k in beside[:6]:
                print("   picture %d: %s" % (k, lines[k][lines[k].find("kind="):] if k < len(lines) else "?"))
                if a.shots:
                    with open(os.path.join(a.shots, "%s_%d.png" % (re.sub(r"\W+", "_", what), k)), "wb") as f:
                        f.write(pngio.encode(WIDE, HIGH, b"".join(b"\0" + line.tobytes() for line in filmed()[k]), colour=2, level=1))
            n = gamectl.numbers(me.send("overlaysync"))
            lost = int(n["no_stamp"]) + int(n["outside"])
            check(lost <= 0.01 * int(n["frames"]), "%s: the time of the picture is known (%d of %s without, %d the one before's)" % (
                what, lost, n["frames"], sum("time=kept" in x for x in lines)))

        place(me, 0, 0, -90)
        place(he, 10, 3, 0)
        time.sleep(10)
        for mode in a.modes:
            cap, between = MODES[mode]
            me.run("setting display.frame_cap %d" % cap, "setting display.frame_interp %d" % between)
            time.sleep(2)
            place(me, 0, 0, -90)
            place(he, 10, 3, 0)
            time.sleep(2)
            still = [r for r in film(20) if r]
            if not check(len(still) > 5, "%s: a name over the standing player" % mode):
                continue
            base = float(np.median([r[3] - r[0] for r in still]))
            judge(mode + ", the camera turns", film(110, lambda: turn(900)), base)
            place(he, 10, -9, 0)
            time.sleep(1)
            hold([he], ("W", "Shift"), True)
            judge(mode + ", the other runs past", film(60), 0.0)
            hold([he], ("W", "Shift"), False)
            place(me, 0, 0, -90)
            place(he, 5, 2, -90)
            time.sleep(1)
            hold(games, ("W", "Shift"), True)
            time.sleep(1)
            judge(mode + ", both run", film(110, lambda: turn(400)), 0.0, limit=16.0)  # close by: the head itself sways that much
            if a.shots:
                me.send("screenshot %s" % os.path.join(a.shots, mode + ".png"))
            hold(games, ("W", "Shift"), False)
            place(me, 0, 0, -90)
            place(he, 24, -17, 0)
            he.send("trainer veh 410 drive")
            time.sleep(3.5)
            car = re.match(r"ok (-?\d+)", he.send("native 03C0 1 $"))  # STORE_CAR_CHAR_IS_IN
            he.run("native 0229 %s 126 126" % (car.group(1) if car else 0), "native 0373")  # CHANGE_CAR_COLOUR: pink
            time.sleep(1)
            judge(mode + ", the other drives past", film(240, lambda: hold([he], "W", True), car=True), None, 1, limit=16.0)
            hold([he], "W", False)
            he.run("native 0362 1 %.1ff %.1ff %.1ff" % (SPOT[0] + 10, SPOT[1] + 3, SPOT[2]))  # out of the car, to that place
            time.sleep(1.5)
            print("   %s; %s" % (me.send("timing stamps"), " ".join("%s=%s" % kv for kv in gamectl.numbers(me.send("perf")).items() if kv[0] in ("game_fps", "host_fps"))))
    finally:
        for g in games:
            g.close()
        shutil.rmtree(work, ignore_errors=True)
    print("%d failed" % len(check.fails))
    return 1 if check.fails else 0


if __name__ == "__main__":
    sys.exit(main())
