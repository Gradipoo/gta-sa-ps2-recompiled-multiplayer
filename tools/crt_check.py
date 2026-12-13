#!/usr/bin/env python3
"""Hidden-run check of the CRT filter (src/render/crt.cpp, Graphics > Filters).

    python3 tools/crt_check.py --exe build/sa --iso SA.iso --data DATA [--port 47731] [--shots DIR]

One hidden game at 2560x1440 (1280x720 points on a Retina Mac), a street at noon with the game's time stopped:
- it starts Off and draws nothing; 0 % strength draws nothing either and its picture is Off's;
- each of the three looks draws, without a refused pipeline, changes the picture and keeps its mean brightness;
- Scan lines puts 224 lines over the picture's height.
--shots keeps the pictures. Exit 1 on a failed check."""
import math
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import cliargs  # noqa: E402
import gamectl  # noqa: E402
from toolchain import read_png  # noqa: E402

LOOKS = {1: "Scan lines", 2: "Flat TV", 3: "Curved TV"}


def row_means(path):
    """The mean brightness of each row, 0..255, from the middle half of the picture (every 5th pixel)."""
    width, _, rows = read_png(path)
    a, b = width // 4 * 3, width // 4 * 9
    return [sum(row[a:b:5]) / len(row[a:b:5]) for row in rows]


def wave(rows, cycles):
    """How strongly the rows go up and down `cycles` times over the picture's height."""
    n = len(rows)
    angle = 2.0 * math.pi * cycles / n
    return math.hypot(sum(v * math.cos(angle * y) for y, v in enumerate(rows)), sum(v * math.sin(angle * y) for y, v in enumerate(rows))) * 2.0 / n


def mean(values):
    return sum(values) / len(values)


def main():
    ap = cliargs.parser(__doc__)
    gamectl.add_hidden_args(ap, 47731, save="outside")
    cliargs.add(ap, ("--shots", "keep the pictures here"))
    a = ap.parse_args()
    check = gamectl.Checks("  ")
    ini = ["iso=" + os.path.abspath(a.iso), "display.scale=2", "display.aspect=0", "display.vsync=0", "display.frame_interp=0",
           "defaults.version=4"]
    with gamectl.HiddenGame(a.exe, a.iso, a.data, a.port, env={"PS2X_HIDDEN_WINDOW": "1280x720"}, keep=a.keep, prefix="crt_check_",
                            ini_lines=ini, save=a.save) as g:
        g.boot()
        g.wait_player()
        for command in ("trainer god 1", "trainer weather 1", "trainer time 12 0 freeze", "trainer tp 2480 -1665 13.4 0"):
            g.send(command)
        time.sleep(10)
        shots = os.path.abspath(a.shots) if a.shots else g.work
        os.makedirs(shots, exist_ok=True)

        def state():
            return gamectl.numbers(g.send("crt"))

        def look(value, strength=100):
            g.send("setting graphics.filter_strength %d" % strength)  # first: 0 % must not draw a single frame
            g.send("setting graphics.crt_filter %d" % value)
            time.sleep(1.0)
            s = state()
            path = os.path.join(shots, "crt_%d_%d.png" % (value, strength))
            g.send("screenshot " + path, 120)
            return s, row_means(path)

        s = state()
        check(s.get("look") == "0" and s.get("drawn") == "0", "starts Off, nothing drawn (look %s, drawn %s)" % (s.get("look"), s.get("drawn")))
        g.send("native 015D 0.0")  # SET_TIME_SCALE: the street stands still
        time.sleep(1)
        _, off = look(0)

        def change(rows):
            below = len(rows) // 3  # the game's help text at the top goes away by itself
            return mean([abs(x - y) for x, y in zip(rows[below:], off[below:])])

        s, zero = look(3, 0)
        check(s.get("active") == "0" and s.get("drawn") == "0", "0 %% strength draws nothing (drawn %s)" % s.get("drawn"))
        check(change(zero) < 1.0, "0 %% strength looks like Off (rows differ by %.2f)" % change(zero))
        drawn = int(look(3)[0].get("drawn", 0))
        s, again = look(0)  # at once: the people still walk
        check(drawn > 0 and s.get("active") == "0" and change(again) < 1.0, "on and Off again: the same picture (rows differ by %.2f)" % change(again))
        for value, name in LOOKS.items():
            s, rows = look(value)
            check(int(s.get("drawn", 0)) > drawn and s.get("failed") == "0", "%s draws (drawn %s, failed %s)" % (name, s.get("drawn"), s.get("failed")))
            drawn = int(s.get("drawn", 0))
            check(change(rows) > 5.0, "%s can be seen (rows differ by %.1f)" % (name, change(rows)))
            ratio = mean(rows) / max(1.0, mean(off))
            check(0.85 < ratio < 1.15, "%s keeps the brightness (%.2f of Off)" % (name, ratio))
            if value == 1:
                lines, beside = wave(rows, 224), max(wave(rows, 200), wave(rows, 248), wave(off, 224))
                check(lines > 10.0 and lines > 5.0 * beside, "224 scan lines (%.1f, beside them %.1f)" % (lines, beside))
        g.stop()
    print("crt_check: %s" % ("ok" if not check.fails else "%d FAILED" % len(check.fails)))
    return 1 if check.fails else 0


if __name__ == "__main__":
    sys.exit(main())
