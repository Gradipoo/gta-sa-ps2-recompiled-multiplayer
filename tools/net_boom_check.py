#!/usr/bin/env python3
"""Thrown and heavy weapons between players (docs/MULTIPLAYER.md), with two real hidden games.

    python3 tools/net_boom_check.py --exe build/sa --iso GAME.iso --data EMPTY_FOLDER [--link 25 5 1] [--only rocket,satchel] [--by guest]

The host (or the guest) uses every weapon on the empty runway, then again with a car of each player, a person and the other player where it struck. Both games
write down what flies and what blows up (`net trace`); health is asked in the game that owns the thing. Exits non-zero when a check fails.
"""
import math
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402
from net_feel_check import SPOT, Pair, last_row, wrap  # noqa: E402
from net_harm_check import lua, target_mod  # noqa: E402

# name: weapon, ammunition, held down (ms), seconds to watch, aims with the right button
WEAPONS = {
    "rocket": (35, 5, 120, 5, True), "seeker": (36, 5, 120, 6, True), "grenade": (16, 5, 500, 6, False), "gas": (17, 5, 500, 8, False),
    "molotov": (18, 5, 500, 8, False), "satchel": (39, 5, 400, 4, False),
}


def things(rows, word):
    """{(slot, address): [(ms, numbers)]} of everything named word0, word1 .."""
    out, live = {}, {}
    for r in rows:
        here = {k: v for k, v in r.items() if k.startswith(word)}
        for k, v in here.items():
            if k not in live or (word == "proj" and live[k][-1][1][8] != v[8]) or (word == "boom" and math.dist(live[k][-1][1][1:4], v[1:4]) > 0.01):
                live[k] = []
                out[(k, len(out))] = live[k]
            live[k].append((r["t"][0], v))
        for k in [k for k in live if k not in here]:
            del live[k]
    return [v for v in out.values()]


def told_of(rows, t0):
    flies, booms = things(rows, "proj"), [b for b in things(rows, "boom") if b[0][0] < rows[-1]["t"][0] - 500]  # a later one may miss the end of the other game's
    say = ["%s %.1f m/s at %+.0f ms, to (%.1f %.1f %.1f) in %.0f ms" % ("thing %d" % f[0][1][0], math.hypot(*f[0][1][5:8]), f[0][0] - t0, *f[-1][1][2:5], f[-1][0] - f[0][0]) for f in flies]
    say += ["blast kind %d at %+.0f ms (%.1f %.1f %.1f)" % (b[0][1][0], b[0][0] - t0, *b[0][1][1:4]) for b in booms]
    return flies, booms, "; ".join(say) or "nothing"


class Range:
    def __init__(self, p, a):
        self.p, self.a, self.turn = p, a, 0
        self.owner, self.other, self.car = p.host, "p1", "is1"  # whose rules count; the player who does not throw, as the thrower's trace names them
        if a.by == "guest":  # from here on p.host is the one who throws
            p.host, p.guest = p.guest, p.host
            p.games.reverse()
            self.other, self.car = "p0", "is0"

    def stand(self):
        """the host looks north on a clean piece of runway, the guest beside and ahead, out of the way"""
        p = self.p
        p.both("trainer clear 300")
        self.x, self.y = SPOT[0], SPOT[1]
        p.host.send("trainer tp %f %f %f" % (self.x, self.y, SPOT[2]))
        p.guest.send("trainer tp %f %f %f" % (self.x + 14, self.y + 4, SPOT[2]))
        time.sleep(4)
        lua(p.host, "player.setHeading(0)")
        time.sleep(0.5)

    def level(self, down=0.06):
        """the camera north and a little down"""
        end = time.time() + 8
        while time.time() < end:
            row = last_row(self.p.files[0])
            if not row or "cam" not in row:
                time.sleep(0.05)
                continue
            f = row["cam"][4:7]
            off, up = wrap(math.atan2(-f[0], f[1])), math.asin(max(-1, min(1, f[2]))) + down
            if abs(off) < 0.02 and abs(up) < 0.02:
                return True
            self.p.host.send("mouse %d %d 1" % (round(off * 200), round(up * 200)))
            time.sleep(0.12)
        return False

    def use(self, name, tag):
        """fires or throws once; both games' rows and the moment of the button"""
        weapon, ammo, hold, watch, aims = WEAPONS[name]
        p = self.p
        p.host.send("trainer weapon %d %d" % (weapon, ammo))
        time.sleep(1.5)
        p.record("%s_%s" % (name, tag))
        time.sleep(0.3)
        if aims:
            p.host.send("key MouseRight down")
            time.sleep(0.8)
            if not self.level():
                print("     (the camera would not turn north)", flush=True)
        start = self.now()
        p.host.send("key MouseLeft down")
        time.sleep(hold / 1000)
        p.host.send("key MouseLeft up")
        time.sleep(0.5)
        p.picture("%s_%s" % (name, tag))
        time.sleep(watch)
        if name == "satchel":
            self.lit = self.now()
            p.host.send("trainer weapon 40 1")
            time.sleep(1.0)
            p.host.send("press MouseLeft 150")
            time.sleep(0.3)
            p.picture("%s_%s_blast" % (name, tag))
            time.sleep(3)
        p.host.send("key MouseRight up")
        host, guest = p.recorded()
        return host, guest, start

    def now(self):
        with open(self.p.files[0], errors="replace") as f:
            f.seek(0, 2)
            f.seek(max(0, f.tell() - 4000))
            lines = [x for x in f.read().split("\n")[1:-1] if " t=" in x]
        return float(lines[-1].split(" t=")[1].split()[0]) if lines else 0.0


def health(g, what):
    return float(lua(g, "return " + what))


BLOWS = ("rocket", "seeker", "grenade", "molotov", "satchel")
SPARES = ("gas", "molotov")  # a known limit (docs/MULTIPLAYER.md): they do nothing to other players and the persons of their games
LATE_MS, APART, CAR = 250.0, 1.0, 4  # 4: the kind of a car's own explosion


def path_gap(mine, theirs):
    """how far the copy ever is from the line that the thing flew along"""
    def off(p):
        best = 1e9
        for (_, v), (_, w) in zip(mine, mine[1:]):
            a, b = v[2:5], w[2:5]
            d = [y - x for x, y in zip(a, b)]
            n = sum(x * x for x in d)
            f = max(0.0, min(1.0, sum((q - x) * e for q, x, e in zip(p, a, d)) / n)) if n else 0.0
            best = min(best, math.dist(p, [x + f * e for x, e in zip(a, d)]))
        return best
    return max(off(v[2:5]) for _, v in theirs)


def same_in_both(check, name, host, guest, t0):
    """one throw: the thing and its explosion, once in each game, at the same place"""
    flies, booms, say = told_of(host, t0)
    copies, shown, said = told_of(guest, t0)
    print("     host sees:  %s\n     guest sees: %s" % (say, said), flush=True)
    ok = check(len(flies) >= 1 and len(copies) == len(flies), "%s: the other game shows it: %d of %d" % (name, len(copies), len(flies)))
    if ok:
        late = copies[0][0][0] - flies[0][0][0]
        check(late < LATE_MS, "%s: %.0f ms later" % (name, late))
        gap = path_gap(flies[0], copies[0])
        check(gap < APART, "%s: it flies the same way: %.2f m beside it at most" % (name, gap))
    cars = [sorted((v for v in b if v[0][1][0] == CAR), key=lambda v: v[0][1][1]) for b in (booms, shown)]
    booms, shown = [[v for v in b if v[0][1][0] != CAR] for b in (booms, shown)]
    check(len(cars[0]) == len(cars[1]) and all(abs(a[0][0] - b[0][0]) < 400 for a, b in zip(*cars)),
          "%s: the same cars blow up, at the same time: %s ms later in the other game" % (name, ["%.0f" % (b[0][0] - a[0][0]) for a, b in zip(*cars)]))
    if name.split()[0] in BLOWS:
        check(len(booms) >= 1 and len(shown) == len(booms), "%s: explosions in the thrower's game %d, in the other %d" % (name, len(booms), len(shown)))
        for a, b in zip(booms, shown):
            check(a[0][1][0] == b[0][1][0] and math.dist(a[0][1][1:4], b[0][1][1:4]) < APART and b[0][0] - a[0][0] < LATE_MS,
                  "%s: the same kind (%d, %d), %.2f m apart, %.0f ms later" % (name, a[0][1][0], b[0][1][0], math.dist(a[0][1][1:4], b[0][1][1:4]), b[0][0] - a[0][0]))
    return flies, booms


def one_weapon(r, name):
    p, check = r.p, r.p.check
    r.stand()
    host, guest, t0 = r.use(name, "empty")
    flies, booms = same_in_both(check, name, host, guest, t0)
    if not flies:
        return
    end = booms[0][0][1][1:4] if booms else flies[0][-1][1][2:5]
    end = (end[0], min(end[1], r.y + 45), SPOT[2])
    if name != "gas":
        targets(r, name, end)
    for rules in (4, 6):
        r.stand()
        r.owner.send("net rules %d" % rules)
        p.guest.send("trainer god 0")
        p.guest.send("trainer tp %f %f %f" % (end[0], end[1] + 2.5, SPOT[2]))
        time.sleep(3)
        lua(p.guest, "player.setHealth(100)")
        had = health(p.guest, "player.health()")
        host = r.use(name, "friend%d" % rules)[0]
        left = min([float(x[r.other][6]) for x in host if r.other in x] + [had])  # afterwards a dead player may stand in front of the hospital, healthy
        check(left < had if rules == 6 and name not in SPARES else left >= had, "%s: the other player, hurting %s: %.0f -> %.0f" % (name, "allowed" if rules == 6 else "not allowed", had, left))
        left = health(p.guest, "player.health()")
        p.guest.send("trainer god 1")
        time.sleep(8 if left <= 0 else 0.5)
    r.owner.send("net rules 4")


def targets(r, name, end):
    """a car and a person of each player, the same way beside the place: each loses about the same, whoever it belongs to"""
    p, check = r.p, r.p.check
    r.stand()
    for g, dx in ((p.host, -1), (p.guest, 1)):
        lua(g, "if C then world.deleteVehicle(C) end C = world.spawnVehicle(400, %f, %f, %f, 0) vehicle.setHealth(C, 1000)" % (end[0] + 3.4 * dx, end[1] + 2, SPOT[2]))
        lua(g, "if T then world.deletePed(T) end T = world.spawnPed(7, 4, %f, %f, %f) ped.setHealth(T, 1000) game.native(0x04D7, T, 1)" % (end[0] + dx, end[1] + 2.5, SPOT[2] - 1))
    time.sleep(3)
    host, guest, t0 = r.use(name, "targets")
    same_in_both(check, name + " among cars", host, guest, t0)
    left = [health(g, w) for w in ("vehicle.health(C)", "ped.health(T)") for g in p.games]
    print("     left of 1000: the host's car %.0f, the guest's car %.0f, the host's person %.0f, the guest's person %.0f" % tuple(left), flush=True)
    lost = [1000 - max(0.0, x) for x in left]
    check(lost[2] > 0 and (lost[3] > 0 or name in SPARES), "%s: the persons are hurt, whoever looks after them" % name)
    check(lost[3] < 1.6 * lost[2] + 30 and lost[1] < 1.6 * lost[0] + 60, "%s: the other player's lose no more than the thrower's: worked out once" % name)
    for g in p.games:
        lua(g, "if C then world.deleteVehicle(C) C = nil end if T then world.deletePed(T) T = nil end")


def how_many(p):
    """things with their owner's game: how many are there now"""
    p.record("count")
    time.sleep(0.4)
    return [max([sum(1 for k in r if k.startswith("proj")) for r in rows] or [0]) for rows in p.recorded()]


def satchels(r):
    """one sticks to the guest's car and rides along; nobody else's detonator blows it; a thrower who leaves takes theirs along"""
    p, check = r.p, r.p.check
    r.stand()
    p.guest.send("trainer tp %f %f %f" % (r.x, r.y + 7, SPOT[2]))
    time.sleep(1)
    p.guest.send("trainer veh 400 drive")
    time.sleep(4)
    row = p.guest.send("net").split(" me=car,")
    if not check(len(row) == 2, "satchel: the guest is in a car"):
        return
    x, y = [float(v) for v in row[1].split(",")[:2]]
    p.guest.send("trainer god 0")
    p.host.send("trainer tp %f %f %f" % (x, y - 5, SPOT[2]))
    time.sleep(3)
    lua(p.host, "player.setHeading(0)")
    p.host.send("trainer weapon 39 5")
    time.sleep(1.5)
    p.record("satchel_ride")
    p.host.send("press MouseLeft 400")
    time.sleep(3)
    p.guest.send("key W down")
    time.sleep(2.5)
    p.picture("satchel_ride")
    p.guest.send("key W up")
    time.sleep(2)
    host, guest = p.recorded()
    rides = []
    for rows in (host, guest):  # the satchel as seen from the guest's car, in each game
        r1 = [(next(v for k, v in x.items() if k.startswith("proj")), x[r.car]) for x in rows if r.car in x and any(k.startswith("proj") for k in x)]
        rides.append([math.dist(a[2:5], c[4:7]) for a, c in r1[-60:]] if r1 else [])
    far = math.dist(host[-1][r.car][4:6], (x, y))
    check(far > 10, "satchel: the car drove %.0f m" % far)
    if check(all(rides), "satchel: it is there in both games after the ride"):
        check(all(max(d) < 4.5 for d in rides) and abs(sum(rides[0]) / len(rides[0]) - sum(rides[1]) / len(rides[1])) < 0.6,
              "satchel: it stays on the car: %.2f m from its middle in the thrower's game, %.2f in the driver's" % tuple(sum(d) / len(d) for d in rides))
    p.guest.send("press F 200")
    time.sleep(3)
    check(how_many(p) == [1, 1], "satchel: still on the car after the driver got out")
    p.guest.send("trainer weapon 40 1")
    time.sleep(1.5)
    p.guest.send("press MouseLeft 200")
    time.sleep(2)
    left = how_many(p)
    check(left == [1, 1], "satchel: the other player's detonator leaves it alone: %s" % left)
    p.guest.send("trainer god 1")
    p.guest.send("trainer tp %f %f %f" % (r.x + 60, r.y, SPOT[2]))
    p.host.send("trainer weapon 40 1")
    time.sleep(1.5)
    p.record("satchel_car")
    p.host.send("press MouseLeft 200")
    time.sleep(0.4)
    p.picture("satchel_car_blast")
    time.sleep(4)
    host, guest = p.recorded()
    check(len(things(host, "boom")) >= 1 and things(guest, "boom"), "satchel: it blows up in both games when its thrower says so")
    r.stand()
    p.host.send("trainer weapon 39 5")
    time.sleep(1.5)
    p.host.send("press MouseLeft 400")
    time.sleep(3)
    there = how_many(p)
    p.record("satchel_left")
    time.sleep(0.5)
    p.host.send("net leave")
    time.sleep(6)
    guest = p.recorded()[1]
    had = any(k.startswith("proj") for k in guest[0])
    check(there == [1, 1] and had and not any(k.startswith("proj") for k in guest[-1]), "satchel: a thrower who leaves takes it along")


def main():
    ap = gamectl.hidden_parser(__doc__, 47980, keep=True, save="outside")
    ap.add_argument("--link", type=int, nargs=3, metavar=("DELAY", "JITTER", "LOSS"))
    ap.add_argument("--only", default=",".join(WEAPONS))
    ap.add_argument("--by", choices=("host", "guest"), default="host", help="who throws")
    ap.add_argument("--shots", help="a folder for pictures")
    a = ap.parse_args()
    a.touch = False
    a.mods = [target_mod(os.path.join(a.data, "..", "boom_mod"))]
    check = gamectl.Checks()
    p = Pair(a, check)
    try:
        if p.start():
            r = Range(p, a)
            for name in a.only.split(","):
                print("-- " + name, flush=True)
                one_weapon(r, name)
            if "satchel" in a.only:
                print("-- satchel on a car", flush=True)
                satchels(r)
            check(all(g.send("trainer status").startswith("ok ped=") for g in p.games), "both games still run")
    finally:
        p.close()
    print("%d failed" % len(check.fails))
    return 1 if check.fails else 0


if __name__ == "__main__":
    sys.exit(main())
