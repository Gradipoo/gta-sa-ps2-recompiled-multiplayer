#!/usr/bin/env python3
"""Hidden-run check that no wall, floor or ceiling goes missing inside: our world drawing against the PS2's own drawing code.

    python3 tools/interior_walls_check.py --exe build/sa --iso SA.iso --data EMPTY_DIR [--port 48680] [--sizes 1280x720,1680x720,1280x360]
                                          [--only motel,casino] [--env NAME=VALUE ...] [--shots DIR]

CJ stands at spots in the Jefferson Motel (every wing), the casinos, Jizzy's, a police station and more, and looks in four directions. Each view
is drawn twice in the same run: natively, then by the PS2's drawing program (the SA_*_TOGGLE file), and the two pictures are compared.
Reported: a view where more than LIMIT of the picture differs clearly. Default sizes: 16:9, 21:9 and 32:9. Exit 1 on any.
Issue #39: in the motel's wings with rooms 5 to 12 every wall reaching past the camera was taken for its back side and left out."""
import os
import re
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402
import interior_check as walk  # noqa: E402
import toolchain  # noqa: E402

# name: (area id, spots)
SPOTS = {
    "motel": (15, ((2217, -1150.5, 1026.3), (2242, -1160, 1029.2), (2243, -1190, 1029.2), (2230, -1189, 1029.2), (2200, -1189, 1029.2),
                   (2193, -1178, 1029.2), (2193, -1166, 1029.2), (2192, -1158, 1029.2), (2194, -1146, 1029.2))),
    "casino": (10, ((2015.4, 1017.1, 997.3), (1994, 1017.8, 995.5), (1965, 1017.8, 993.2))),
    "caligula": (1, ((2233.9, 1710.7, 1012.0), (2235, 1680, 1009), (2235, 1640, 1009.5))),
    "casino3": (12, ((1133.1, -9.6, 1001.2), (1128, -1, 1001.5))),
    "jizzy": (3, ((-2661.0, 1415.7, 922.7), (-2665, 1400, 919.5))),
    "maddogg": (5, ((1299.1, -795.2, 1084.5), (1283, -795, 1085), (1265, -790, 1085))),
    "police": (6, ((246.8, 63.9, 1004.2), (246.5, 80, 1004.5))),
    "home": (3, ((2496, -1695, 1015.2), (2496, -1705, 1015.2))),
    "shop": (6, ((-26.7, -55.7, 1004.1),)),
    "bar": (17, ((493.4, -22.7, 1001.2), (493, -12, 1001.5))),
    "street": (0, ((2495, -1667, 13.8), (2035, 1008, 11.3), (-1990, 138, 28.0))),
}
CLEAR, LIMIT = 90, 0.045  # a pixel differs clearly (sum of the three colours); how much of a picture may (people: up to 3.4%, #39: 5 to 41%)


def points(path):
    """Every 4th point of every 4th row: with Pillow in no time, without it about 10 s a picture"""
    try:
        from PIL import Image
    except ImportError:
        w, _, rows = toolchain.read_png(path)
        return [row[x:x + 3] for row in rows[::4] for x in range(0, 3 * w, 12)]
    im = Image.open(path).convert("RGB")
    w, h = im.size
    raw = im.tobytes()
    return [raw[3 * (y * w + x):3 * (y * w + x) + 3] for y in range(0, h, 4) for x in range(0, w, 4)]


def different(a, b):
    """The share of the picture that differs clearly"""
    pairs = list(zip(points(a), points(b)))
    return sum(abs(p[0] - q[0]) + abs(p[1] - q[1]) + abs(p[2] - q[2]) > CLEAR for p, q in pairs) / max(len(pairs), 1)


def view_png(g, path):
    walk.ask(g, "screenshot " + path)
    for _ in range(40):  # the file is written by another thread
        time.sleep(0.1)
        if os.path.exists(path) and open(path, "rb").read()[-8:-4] == b"IEND":
            return path
    raise TimeoutError("no screenshot " + path)


def one_size(a, size, work):
    ps2 = os.path.join(work, "ps2_draws")
    folder = os.path.join(os.path.abspath(a.shots) if a.shots else work, size)
    os.makedirs(folder, exist_ok=True)
    env = dict(e.split("=", 1) for e in a.env)
    env.update({name: ps2 for name in ("SA_NATIVE_WORLD_TOGGLE", "SA_BLD_NATIVE_TOGGLE", "SA_BLDB_NATIVE_TOGGLE")}, PS2X_HIDDEN_WINDOW=size)
    bad, views = [], 0
    with gamectl.HiddenGame(a.exe, a.iso, a.data, a.port, env=env, prefix="interior_walls_", save="outside") as g:
        g.boot()
        g.run("trainer god 1", "trainer neverwanted 1", "trainer lockweather 1", "trainer time 12 0 freeze",
              "native 03DE 0.0f")  # nobody in the streets
        for name in a.only.split(","):
            area, spots = SPOTS[name]
            worst = 0.0
            for k, (x, y, z) in enumerate(spots):
                walk.ask(g, "trainer tp %.1f %.1f %.1f %d" % (x, y, z, area))
                time.sleep(9.0 if k == 0 else 3.0)
                player = re.findall(r"-?\d+", walk.ask(g, "native 01F5 0 $"))[-1]  # (the teleport lifts him onto the roof where a ceiling is low)
                walk.ask(g, "native 00A1 %s %.1ff %.1ff %.1ff" % (player, x, y, z - 1.0))
                time.sleep(1.5)
                height = walk.spot(g)[2]
                if abs(height - z) > 2.5:  # on the roof, or fallen through: the pictures would not show the rooms
                    bad.append("%s %s spot %d: CJ stands at height %.1f, not %.1f" % (size, name, k, height, z))
                    print("    " + bad[-1], flush=True)
                    continue
                for heading in (0, 90, 180, 270):
                    walk.turn(g, heading)
                    time.sleep(1.2)
                    shot = os.path.join(folder, "%s_%d_%03d_%%s.png" % (name, k, heading))
                    walk.ask(g, "native 015D 0.0f")  # the game's time stands still: people and CJ do not move between the two
                    time.sleep(0.5)
                    ours = view_png(g, shot % "ours")
                    open(ps2, "w").close()
                    time.sleep(0.7)
                    theirs = view_png(g, shot % "ps2")
                    os.remove(ps2)
                    walk.ask(g, "native 015D 1.0f")
                    time.sleep(0.4)
                    share = different(ours, theirs)
                    worst, views = max(worst, share), views + 1
                    if share > LIMIT:
                        bad.append("%s %s spot %d heading %d: %.1f%%" % (size, name, k, heading, 100 * share))
                        print("    " + bad[-1], flush=True)
            print("  %-9s %-9s at most %.2f%% of a view differs" % (size, name, 100 * worst), flush=True)
            why = walk.fault(g)
            if why:
                bad.append("%s %s: %s" % (size, name, why))
                break
    print("  %s: %d views" % (size, views), flush=True)
    return bad


def main():
    ap = gamectl.hidden_parser(__doc__, 48680)
    ap.add_argument("--sizes", default="1280x720,1680x720,1280x360")
    # not the bar: its moving spotlights and smoke alone change up to 12 % of a picture; look at that one by eye (--only bar --shots DIR)
    ap.add_argument("--only", default=",".join(s for s in SPOTS if s != "bar"))
    ap.add_argument("--env", action="append", default=[])
    ap.add_argument("--shots", default="")
    a = ap.parse_args()
    bad = []
    with tempfile.TemporaryDirectory(prefix="interior_walls_shots_") as work:
        for size in a.sizes.split(","):
            bad += one_size(a, size, work)
    print("interior_walls_check: %s" % ("FAILED: " + ", ".join(bad) if bad else "ok"))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
