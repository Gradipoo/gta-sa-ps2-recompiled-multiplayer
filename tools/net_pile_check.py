#!/usr/bin/env python3
"""Cars that stand against each other while players share the streets (docs/MULTIPLAYER.md), with two real hidden games.

    python3 tools/net_pile_check.py --exe build/sa --iso GAME.iso --data EMPTY_FOLDER [--link 25 5 1] [--only NAME,NAME]

The host's car stands against one or two parked ones, against a wall or on a slope; nobody touches it, and it must not move. Then the guest drives into it,
from each side. Some seconds later the car must lie still in both games, at the same place, led by its owner's game again. Last, the host is somewhere else at
once while the guest still stands against its car: the picture has to come along. And who dies while a friend's car knocks them over is dead for both. Exits non-zero when a check fails.
"""
import math
import os
import statistics
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402
from net_feel_check import SPOT, Pair, afoot, drive_at, hurt_at, last_row, wrap  # noqa: E402
from net_harm_check import lua, target_mod  # noqa: E402
from net_play_check import waitFor  # noqa: E402

FLAT, WALL, SLOPE = (SPOT[0], SPOT[1], SPOT[2]), (1490.0, -2645.0, 13.6), (-2382.0, 1000.0, 51.5)
# name, place, the way the host looks (0 north, 90 west), parked cars, where the guest comes from (seen from the car, degrees)
CASES = [("two_%s" % n, FLAT, 0, 1, a) for n, a in (("front", 0), ("left", 90), ("back", 180), ("right", 270))]
CASES += [("three_%s" % n, FLAT, 0, 2, a) for n, a in (("front", 0), ("left", 90), ("back", 180), ("right", 270))]
CASES += [("wall", WALL, 180, 0, 180), ("wall_parked", WALL, 180, 1, 180), ("slope_above", SLOPE, 0, 1, 0), ("slope_below", SLOPE, 0, 1, 180)]
ROOM = 26.0  # metres from the host's car to where the guest gets its own, five metres ahead; a parked car may stand between


def car_of_player(g):
    return tuple(float(v) for v in lua(g, "return vehicle.position(player.vehicle())").replace(",", " ").split()[:3])


def stand(g, at, heading):
    g.send("trainer tp %f %f %f" % tuple(at))
    time.sleep(4)
    lua(g, "player.setHeading(%d)" % (heading % 360))
    time.sleep(0.3)


def last_ms(rows, ms):
    return [r for r in rows if "is0" in r and r["t"][0] > rows[-1]["t"][0] - ms]


def creeps(rows):
    return max(math.dist(r["is0"][4:6], rows[0]["is0"][4:6]) for r in rows)


def between(host, guest):
    a, b = host[-1]["is0"], guest[-1]["is0"]
    return math.dist(a[4:7], b[4:7]), abs(math.degrees(wrap(a[2] - b[2])))


def one_pile(p, name, place, heading, parked, side):
    afoot(p)
    for g in p.games:
        g.send("trainer clear 300")
    stand(p.host, place, heading)
    for _ in range(parked):
        p.host.send("trainer veh 567")
        time.sleep(1.5)
    p.host.send("trainer veh 567 drive")  # where the parked ones are: they push each other apart and touch
    if not p.check(waitFor(lambda: p.how(p.host) == "car", 10), "%s: the host sits in a car" % name):
        return
    p.host.send("key Space down")  # the hand brake: a slope alone must not move it
    time.sleep(2)
    if place is WALL:
        p.host.send("key Space up")
        p.host.send("key W down")
        time.sleep(1.5)
        p.host.send("key W up")
        p.host.send("key Space down")
        time.sleep(1.5)
    car = car_of_player(p.host)
    way = math.radians(heading + side)
    start = (car[0] - ROOM * math.sin(way), car[1] + ROOM * math.cos(way))
    z = car[2] + 0.3 if place is not SLOPE else car[2] + 1.0 + 0.18 * (start[1] - car[1])
    stand(p.guest, (*start, z), heading + side + 180)
    p.guest.send("trainer veh 567 drive")
    if not p.check(waitFor(lambda: p.how(p.guest) == "car", 10), "%s: the guest sits in a car" % name):
        return
    time.sleep(3)
    p.record("pile_" + name)
    time.sleep(2)
    host, guest = p.recorded()
    quiet = [creeps(last_ms(t, 1500)) for t in (host, guest)]
    off, turned = between(host, guest)
    p.check(max(quiet) < 0.05 and off < 0.15, "%s: nobody touches it, and it stands: %.2f and %.2f m, %.2f m apart" % (name, *quiet, off))

    p.record("bump_" + name)
    time.sleep(0.3)
    drive_at(p.guest, "p0", 2.0)
    p.guest.send("key Space down")
    time.sleep(6)
    p.guest.send("key Space up")
    host, guest = p.recorded()
    was = host[0]["is0"][4:6]
    pushed = max(math.dist(r["is0"][4:6], was) for r in host if "is0" in r)
    fast = [r["is1"][3] for r in guest if "is1" in r]
    h, g = last_ms(host, 2000), last_ms(guest, 2000)
    off, turned = between(host, guest)
    quiet = [creeps(t) for t in (h, g)]
    loose = statistics.mean(r["s0"][1] for r in g)
    longest = begin = None
    for r in guest:
        if r["s0"][1] and begin is None:
            begin = r["t"][0]
        elif not r["s0"][1] and begin is not None:
            longest, begin = max(longest or 0, r["t"][0] - begin), None
    print("     %s: hit at %.1f m/s, pushed %.2f m; let go for %.0f ms at most; at the end %.2f m and %.1f degrees apart, moving %.2f and %.2f m in two seconds" %
          (name, max(fast, default=0), pushed, longest or 0, off, turned, *quiet), flush=True)
    p.check(longest is not None and max(fast, default=0) > 5, "%s: the guest's car hits it" % name)
    p.check(off < 0.3 and turned < 4, "%s: some seconds later it is at the same place in both games" % name)
    if place is SLOPE:  # knocked loose it may slide on by its own weight, in its own game; the picture does the same and nothing more
        p.check(abs(quiet[0] - quiet[1]) < 0.15, "%s: it moves alike in both games" % name)
    else:
        p.check(max(quiet) < 0.1, "%s: and lies still" % name)
    p.check(loose == 0, "%s: its owner's game leads it again" % name)


def host_goes(p):
    """the guest stands against the host's car, full throttle, and the host is somewhere else"""
    p.record("leaves")
    p.guest.send("key W down")
    time.sleep(1.5)
    to = (SPOT[0] + 60, SPOT[1], SPOT[2])
    p.host.send("key Space up")
    p.host.send("trainer tp %f %f %f" % to)
    time.sleep(2)
    host, guest = p.recorded()
    p.guest.send("key W up")
    off, turned = between(host, guest)
    p.check(math.dist(host[-1]["is0"][4:6], to[:2]) < 8 and off < 1.0, "the host is gone, and its picture went along: %.2f m apart" % off)


def dies(p):
    """Somebody in the guest's streets dies in the guest's game while the host's car knocks them over: they must fall dead in the host's game just as fast."""
    waits = []
    for turn in range(10):
        afoot(p)
        for g in p.games:
            g.send("trainer clear 300")
        x = SPOT[0] - 60 + 9 * turn
        stand(p.host, (x, SPOT[1], SPOT[2]), 0)
        p.guest.send("trainer tp %f %f %f" % (x - 6, SPOT[1] + 16, SPOT[2]))
        p.host.send("trainer veh 567 drive")
        waitFor(lambda: p.how(p.host) == "car", 10)
        time.sleep(3)
        car = car_of_player(p.host)
        lua(p.guest, "if T then world.deletePed(T) end T = world.spawnPed(7, 4, %f, %f, %f) ped.setHealth(T, 1000)" % (car[0] + 1.0 + 0.1 * (turn % 5), car[1] + 9, SPOT[2] - 1))
        time.sleep(1.5)
        p.record("dies_%d" % turn)
        time.sleep(0.2)
        was, knocked = (last_row(p.files[0]) or {}).get("man"), False
        p.host.send("key W down")
        end = time.time() + 3
        while was and time.time() < end and not knocked:
            man = (last_row(p.files[0]) or {}).get("man")
            knocked = bool(man) and man[0] == was[0] and man[7] > 0 and math.hypot(*man[4:6]) > 2.5
        lua(p.guest, "game.native(0x0851, T, 5000, 0)")
        p.host.run("key W up", "key Space down")
        time.sleep(3)
        p.host.send("key Space up")
        here, there = p.recorded()
        own, copy = hurt_at(there, "man", 0), hurt_at(here, "man", 0)
        if own or copy:
            waits.append(copy - own if own and copy else 9999)
            print("     %s by the host's car; dead in the host's game %.0f ms after the guest's" % ("shoved" if knocked else "hit", waits[-1]), flush=True)
    p.check(len(waits) >= 8 and max(abs(w) for w in waits) < 400, "who is run over is dead in both games at once: %s ms" % [round(w) for w in waits])


def main():
    ap = gamectl.hidden_parser(__doc__, 47990, keep=True, save="outside")
    ap.add_argument("--link", type=int, nargs=3, metavar=("DELAY", "JITTER", "LOSS"))
    ap.add_argument("--only", help="the cases to run: " + ", ".join([c[0] for c in CASES] + ["dies"]))
    a = ap.parse_args()
    a.touch, a.shots = False, None
    a.mods = [target_mod(os.path.join(a.data, "..", "pile_mod"))]
    check = gamectl.Checks()
    p = Pair(a, check)
    try:
        if p.start():
            for c in CASES:
                if not a.only or c[0] in a.only.split(","):
                    one_pile(p, *c)
                    if c[0] in ("two_back", "three_left"):
                        host_goes(p)
            if not a.only or "dies" in a.only.split(","):
                dies(p)
            check(all(g.send("trainer status").startswith("ok ped=") for g in p.games), "both games still run")
    finally:
        p.close()
    print("%d failed" % len(check.fails))
    return 1 if check.fails else 0


if __name__ == "__main__":
    sys.exit(main())
