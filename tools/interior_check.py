#!/usr/bin/env python3
"""Hidden-run check of the big interiors: CJ walks through the yellow markers, in and out, as a player does.

    python3 tools/interior_check.py --exe build/sa --iso SA.iso --data EMPTY_DIR [--port 48610] [--rounds 2] [--only casino,motel]
                                    [--ini KEY=VALUE ...] [--env NAME=VALUE ...] [--size 1280x720] [--drive N] [--shots DIR]

One game from the test save (outside). For each door: CJ stands a few steps before it, walks into the marker, the interior
loads, he looks around once, walks out through the marker inside, and comes back out where the door is. Doors the story keeps
shut are opened first (script command 07FB). The two aircraft interiors have no door on the map: CJ is put into them.
Reported: a game that ended, a guest fault, a game thread that stopped, a door that did not work. Exit 1 on any.
--ini: lines of the run's sa.ini (a setting's key, e.g. limits.ram=32); --env: switches; --drive N: first N jumps across the whole
map, so that the memory is full when the first door opens (issue #40 was a crash at the casino's door)."""
import math
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402

# name: (the door's name in the game, marker outside, the place in front of it, marker inside, the place behind it, area id)
DOORS = {
    "casino": ("TRICAS", (2019.5, 1007.1), (2026.0, 1007.0, 10.9), (2018.9, 1017.1), (2015.4, 1017.1), 10),
    "caligula": ("MAFCAS", (2196.9, 1676.5), (2190.4, 1676.4, 12.4), (2233.9, 1714.7), (2233.9, 1710.7), 1),
    "casino3": ("CASINO2", (1659.4, 2249.7), (1659.4, 2256.0, 11.0), (1133.1, -12.8), (1133.1, -9.6), 12),
    "bar": ("BAR1", (2507.4, 1242.3), (2507.4, 1247.5, 10.8), (493.4, -24.9), (493.4, -22.7), 17),
    "strip2": ("STRIP2", (2543.2, 1025.2), (2543.2, 1019.5, 10.8), (1212.0, -25.9), (1212.0, -28.7), 3),
    "jizzy": ("PDOMES", (-2661.3, 1424.4), (-2662.4, 1428.4, 23.9), (-2661.0, 1417.7), (-2661.0, 1415.7), 3),
    "motel": ("MOTEL1", (2232.9, -1159.7), (2226.5, -1159.8, 25.8), (2214.3, -1150.5), (2216.3, -1150.5), 15),
    "lastrip": ("LASTRIP", (2421.5, -1220.7), (2421.5, -1226.0, 25.3), (1204.8, -12.8), (1204.8, -10.5), 2),
    "maddogg": ("MDDOGS", (1298.3, -798.0), (1299.6, -805.5, 84.2), (1299.1, -796.8), (1299.1, -795.2), 5),
    "shop": ("X7_11S", (1352.3, -1758.3), (1352.3, -1753.0, 13.5), (-26.7, -57.8), (-26.7, -55.7), 6),
    "police": ("POLICE1", (1555.0, -1675.0), (1549.5, -1675.0, 15.4), (246.8, 62.2), (246.8, 63.9), 6),
    "home": ("CARLS", (2495.3, -1690.7), (2495.3, -1686.5, 13.6), (2496.0, -1692.7), (2496.0, -1695.0), 3),
}
# not in the default round: the first steps into CJ's house start a scene of the story, the police station is still closed in the test save
STORY = ("home", "police")
# aircraft: (x, y, z, area id)
CABINS = {"andromada": (315.9, 984.5, 1959.2, 9), "airliner": (2.4, 33.1, 1199.6, 1)}
# the cheats that change who walks the streets (their place in the game's cheat table): they swap the same list as the casinos' doors
PED_CHEATS = (39, 40, 41, 42, 44, 45, 70, 77)
# the people of a place: the door must leave exactly these in the game's list of loaded pedestrian models (bars, strip clubs: the first ones)
PEOPLE = {"casino": (12, 20, 38, 43, 94, 91, 58, 83), "caligula": (9, 40, 59, 98, 56, 82, 95, 14),
          "bar": (12, 56, 93, 101, 20, 22, 58, 60), "strip2": (256, 257), "lastrip": (87, 244, 246)}
TOUR = ((2495, -1667, 13.4), (-1990, 138, 27.5), (2035, 1008, 10.9), (-2230, -1740, 480), (1480, -1660, 14), (-180, 1100, 19.7),
        (-2650, 1410, 7.1), (2300, 2450, 10.8), (200, -150, 1.6), (-1600, 2650, 55.8))
STOP = re.compile(r"guest-branch:missing-target|guest fault|game thread stopped|no function for|Segmentation|unhandled|crash report", re.I)


def ask(g, command, timeout=60.0):
    try:
        return g.send(command, timeout)
    except (OSError, TimeoutError):
        return ""


def spot(g):
    m = re.search(r"pos=([-\d.]+),([-\d.]+),([-\d.]+)", ask(g, "trainer status"))
    return tuple(float(v) for v in m.groups()) if m else (0.0, 0.0, 0.0)


def far(a, b):
    return math.hypot(a[0] - b[0], a[1] - b[1])


def turn(g, heading):
    """CJ looks that way (degrees, 0 = north, counter-clockwise), the camera stands behind him"""
    m = re.findall(r"-?\d+", ask(g, "native 01F5 0 $"))
    if m:
        ask(g, "native 0173 %s %.1ff" % (m[-1], heading))
        ask(g, "native 0373")


def bearing(a, b):
    return math.degrees(math.atan2(b[1] - a[1], b[0] - a[0])) - 90.0


def walk_to(g, to, done, secs=12.0):
    end = time.time() + secs
    ask(g, "key W down")
    try:
        while time.time() < end and g.proc.poll() is None:
            if done():
                return True
            here = spot(g)
            if far(here, to) > 1.0:  # nearer he walks straight on: turning at every step, he would circle around the marker
                turn(g, bearing(here, to))
            time.sleep(0.2)
    finally:
        ask(g, "key W up")
    return done()


def settled(g, near, area, secs=60.0):
    """The door's black picture is over: CJ stands at the other side, and the scripts take commands again"""
    end = time.time() + secs
    while time.time() < end and g.proc.poll() is None:
        if g.area() == area and far(spot(g), near) < 12.0 and ask(g, "native 01F5 0 $").startswith("ok"):
            time.sleep(3.0)
            return True
        time.sleep(0.5)
    return False


def fault(g):
    if g.proc.poll() is not None:
        return "the game ended, code %s" % g.proc.poll()
    with open(g.log_path, errors="replace") as fh:
        m = STOP.search(fh.read())
    if m:
        return "in the log: " + m.group(0)
    return "" if ask(g, "ping", 20.0) == "ok" else "the game no longer answers"


def loaded_people(g):
    """The game's list of loaded pedestrian models, as far as `newids loadedveh` shows it (the first 16)"""
    m = re.search(r"models=\[([\d,]*)", ask(g, "newids loadedveh"))
    return [int(v) for v in m.group(1).strip(",").split(",")] if m else []


def visit(g, name, shot):
    """One walk in and out; "" or what went wrong"""
    door, out, front, inner, behind, area = DOORS[name]
    ask(g, "native 07FB '%s' 1" % door)
    for _ in range(2):  # passers-by can push him past the marker
        ask(g, "trainer tp %.1f %.1f %.1f" % front)
        time.sleep(8.0)
        ask(g, "native 07FB '%s' 1" % door)
        if walk_to(g, out, lambda: g.area() == area, 15.0) or fault(g):
            break
    if g.area() != area:
        return fault(g) or "the door outside did not work (CJ at %.1f, %.1f, %.1f)" % spot(g)
    if not settled(g, behind, area):
        return fault(g) or "the interior never came"
    if name in PEOPLE:
        people = loaded_people(g)
        print("    people of %s: %s" % (name, people), flush=True)
        if people[:len(PEOPLE[name])] != list(PEOPLE[name]):
            return "the place's own people are not in the list: %s" % people
    heading = bearing(inner, behind)
    for k in range(4):
        turn(g, heading + 90 * k)
        time.sleep(1.2)
        if k in (0, 2):
            shot("%s_%d" % (name, k))
    if not walk_to(g, inner, lambda: g.area() == 0, 15.0):
        return fault(g) or "the door inside did not work (CJ at %.1f, %.1f, %.1f)" % spot(g)
    if not settled(g, front, 0):
        return fault(g) or "the street never came back"
    shot(name + "_out")
    return fault(g)


def cabin(g, name, shot):
    x, y, z, area = CABINS[name]
    ask(g, "trainer tp %.1f %.1f %.1f %d" % (x, y, z, area))
    time.sleep(8.0)
    for k in range(4):
        turn(g, 90 * k)
        time.sleep(1.0)
        if k in (0, 2):
            shot("%s_%d" % (name, k))
    ask(g, "trainer tp 2495 -1667 13.4")
    time.sleep(6.0)
    return fault(g)


def ped_cheats(g):
    """Every pedestrian cheat on and off again, with time for the new people to load"""
    for index in PED_CHEATS:
        for state in ("on", "off"):
            ask(g, "trainer cheat %d" % index)
            if state == "on":
                print("    people of cheat %d: %s" % (index, loaded_people(g)), flush=True)
            time.sleep(4.0)
            why = fault(g)
            if why:
                return "cheat %d %s: %s" % (index, state, why)
    return ""


def main():
    ap = gamectl.hidden_parser(__doc__, 48610, keep=True)
    ap.add_argument("--rounds", type=int, default=2)
    ap.add_argument("--only", default=",".join([d for d in DOORS if d not in STORY] + list(CABINS) + ["cheats"]))
    ap.add_argument("--ini", action="append", default=[])
    ap.add_argument("--env", action="append", default=[])
    ap.add_argument("--size", default="1280x720")
    ap.add_argument("--drive", type=int, default=0)
    ap.add_argument("--shots", default="")
    a = ap.parse_args()
    env = dict(e.split("=", 1) for e in a.env)
    env["PS2X_HIDDEN_WINDOW"] = a.size
    if a.shots:
        os.makedirs(a.shots, exist_ok=True)
    bad = []
    with gamectl.HiddenGame(a.exe, a.iso, a.data, a.port, env=env, keep=a.keep, prefix="interior_", save="outside",
                            ini_lines=a.ini, ini_env=True) as g:
        shot = gamectl.Shots(lambda c: ask(g, c), os.path.abspath(a.shots) if a.shots else None)
        g.boot()
        g.run("trainer god 1", "trainer neverwanted 1", "trainer lockweather 1", "trainer time 12 0 freeze")
        for n in range(a.drive):
            ask(g, "trainer tp %.1f %.1f %.1f" % TOUR[n % len(TOUR)])
            time.sleep(6.0)
        print("limits:", ask(g, "limits")[:260], flush=True)
        for n in range(a.rounds):
            for name in a.only.split(","):
                why = ped_cheats(g) if name == "cheats" else cabin(g, name, shot) if name in CABINS else visit(g, name, shot)
                print("  round %d %-10s %s" % (n + 1, name, why or "ok"), flush=True)
                if why:
                    bad.append("%s: %s" % (name, why))
                if g.proc.poll() is not None or "log" in why or "answers" in why:
                    g.keep = True
                    break
            else:
                continue
            break
        print("limits:", ask(g, "limits")[:260], flush=True)
    print("interior_check: %s" % ("FAILED: " + "; ".join(bad) if bad else "ok"))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
