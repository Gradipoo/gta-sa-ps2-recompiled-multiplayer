#!/usr/bin/env python3
"""More friends than seats, and the radio in a shared car (docs/MULTIPLAYER.md), with three real hidden games.

    python3 tools/net_seats_check.py --exe build/sa --iso GAME.iso --data EMPTY_FOLDER [--link 25 5 1] [--only radio,full,out,cinema]

Radio: the passengers hear the driver's station, follow a change and "off", cannot change it themselves, nothing starts over while nothing
changes, and afterwards each has a radio of their own again. Seats: a full car at every door, the last seat for two at the same moment, a
passenger or the driver who gets out or leaves the game, a seat one of the game's own people has. Out: a passenger who presses the
button again and again. Cinema: the
driver's cinematic camera is everybody's in the car, cut at the same moment, and each has their own view again afterwards. Exits non-zero when a check fails.
"""
import os
import re
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402
from mission_start_check import guest_bytes  # noqa: E402
from net_harm_check import lua, target_mod  # noqa: E402
from net_hard_check import Pair, stopped  # noqa: E402
from net_live_check import SPOT, parse_net  # noqa: E402
from net_play_check import field, together, waitFor  # noqa: E402

ADDRESS = "127.0.0.1:7845"
RADIO, STARTED = 0x881940, 0x5C  # the radio, and when its track was started
OFF = 12
ZOOM = 0x6FE530 + 0xB4  # the view the camera button has chosen in a vehicle (src/game/sa_addr.h kCamCarZoom): 0 bumper, 1 to 3, 5 cinematic
INFERNUS, SULTAN, POLICE, BIKE = 411, 560, 596, 522


class Party:
    def __init__(self, games, check):
        self.games, self.check = games, check
        self.host, self.a, self.b = games
        self.p = Pair(games[:2], check)

    def how(self, g):
        return self.p.how(g)

    def all_how(self):
        return [self.how(g) for g in self.games]

    def at(self, g):
        here = parse_net(g.send("net"))
        return here["me"][1:4] if here and here["me"] else (0, 0, 0)

    def number(self, g):
        m = re.search(r" id=(\d)", g.send("net"))
        return int(m.group(1)) if m else -1

    def model(self, g):
        return int(float(lua(g, "local v = player.vehicle() return v and vehicle.model(v) or 0") or 0))

    def radio(self, g):
        return int(field(g, "radio") or 0)

    def started(self, g):
        return struct.unpack("<I", guest_bytes(g, RADIO + STARTED, 4))[0]

    def full_lines(self, g):
        return open(g.log_path, errors="replace").read().count("[net] the car is full")

    def foot(self, *of):
        """everybody on foot on the empty runway, 8 m apart"""
        for k, g in enumerate(self.games):
            if of and g not in of:
                continue
            waitFor(lambda: self.how(g), 40)
            if self.how(g) != "foot":
                g.send("native 0362 1 %ff %ff %ff" % (SPOT[0], SPOT[1] + 8 * k, SPOT[2]))
                waitFor(lambda: self.how(g) == "foot", 6)
        time.sleep(0.5)  # everybody is out first: a car that goes while friends sit in it is theirs, and stays
        for g in of or self.games:
            lua(g, "if V then pcall(world.deleteVehicle, V) end V = nil")  # the streets are shared: left here, the others could get into it
            g.send("trainer tp %f %f %f" % (SPOT[0] - 12, SPOT[1] + 8 * k, SPOT[2]))
        time.sleep(1)

    def drive(self, g, model):
        lua(g, "player.setHeading(0)")
        time.sleep(0.5)
        g.send("trainer veh %d drive" % model)
        waitFor(lambda: self.how(g) == "car", 10)
        lua(g, "V = player.vehicle()")
        n = self.number(g)
        return waitFor(lambda: all(o is g or self.p.sees(o, n) == "car" for o in self.games), 15)

    def beside(self, g, driver, dx, dy=0.0):
        """`g` stands dx to the right and dy ahead of the driver's car, as the world's axes go (the car points north)"""
        x, y, z = self.at(driver)
        g.send("trainer tp %f %f %f" % (x + dx, y + dy, SPOT[2]))
        time.sleep(1.5)

    def board(self, g, driver, dx=2.5):
        self.beside(g, driver, dx)
        g.send("press F 200")
        return waitFor(lambda: self.how(g) == "ride", 5)

    def moves(self, g):
        """whoever stayed on foot is not stuck"""
        def at():  # also without a session, where "net" tells of no place
            return [float(v) for v in lua(g, "local x, y = player.position() return x .. ' ' .. y").split()[-2:]]

        x, y = at()
        for key in ("W", "S", "A"):
            g.send("press %s 900" % key)
            time.sleep(1.3)
            u, v = at()
            if abs(u - x) + abs(v - y) > 1.0:
                return True
        return False

    def well(self, what):
        ok = self.check(not any(stopped(g) for g in self.games), "%s: all three games run" % what)
        self.foot()
        return ok and self.check(waitFor(lambda: all(self.p.sees(g, self.number(o)) == "foot" for g in self.games for o in self.games if o is not g), 20),
                                 "%s: everybody stands there for everybody" % what)


def radio(t):
    check = t.check
    driver, a, b = t.games

    def same(seconds=12):
        return waitFor(lambda: 0 < t.radio(driver) == t.radio(a) == t.radio(b), seconds)

    def stations():
        return " / ".join(str(t.radio(g)) for g in t.games)

    t.drive(driver, SULTAN)
    check(t.board(a, driver) and t.board(b, driver, -2.5), "radio: two friends in the driver's car")
    check(same(), "radio: all hear the same station: " + stations())
    time.sleep(6)
    before = [t.started(g) for g in t.games]
    was = t.radio(driver)
    a.send("press Up 150")
    time.sleep(7)
    check([t.radio(g) for g in t.games] == [was] * 3, "radio: a passenger's button changes nothing: " + stations())
    check([t.started(g) for g in t.games] == before, "radio: and the music goes on in every game")
    driver.send("press Up 150")
    check(waitFor(lambda: t.radio(driver) != was, 5) and same(), "radio: the driver changes it, the others follow: %d to %s" % (was, stations()))
    time.sleep(6)
    check(same(1) and all(x != y for x, y in zip(before, [t.started(g) for g in t.games])), "radio: and it plays in every game: " + stations())
    driver.send("native 041E %d" % (OFF - 1))
    check(waitFor(lambda: t.radio(driver) == OFF, 8) and same(), "radio: the driver switches it off: " + stations())
    driver.send("native 041E 4")
    check(waitFor(lambda: t.radio(driver) == 5, 8) and same(), "radio: and on again: " + stations())
    time.sleep(5)
    a.send("press F 200")
    check(waitFor(lambda: t.how(a) == "foot", 8) and waitFor(lambda: t.radio(a) == 0, 5), "radio: who gets out hears none")
    t.foot(a)
    t.drive(a, INFERNUS)
    time.sleep(6)
    own = t.radio(a)
    check(own > 0, "radio: in a car of their own they have their own: %d" % own)
    a.send("press Up 150")
    check(waitFor(lambda: t.radio(a) not in (0, own), 5), "radio: and their buttons work again: %d to %d" % (own, t.radio(a)))
    check(t.radio(driver) == t.radio(b) == 5, "radio: the other car does not mind")
    t.foot()
    for name, model in (("police car", POLICE), ("motorbike", BIKE)):
        t.drive(driver, model)
        t.board(a, driver)
        time.sleep(6)
        check(t.how(a) == "ride" and t.radio(a) == t.radio(driver), "radio: %s: %d / %d" % (name, t.radio(driver), t.radio(a)))
        t.foot()
    t.well("radio")


def full(t):
    check = t.check
    driver, a, b = t.games

    def left_alone():
        return t.all_how() == ["car", "ride", "foot"]

    t.drive(driver, INFERNUS)
    check(t.board(a, driver), "two-seater: a friend rides along")
    before = t.full_lines(b)
    for name, dx, dy in (("driver's door", -1.8, 0.0), ("passenger's door", 1.8, 0.0), ("front", 0.0, 3.3), ("back", 0.5, -3.3), ("8 m away", 8.0, 0.0)):
        t.beside(b, driver, dx, dy)
        for _ in range(3):
            b.send("press F 200")
            time.sleep(1.2)
        time.sleep(2)
        check(left_alone(), "two-seater, full: the third at the %s: %s" % (name, " / ".join(t.all_how()))) or print("     the third sits in a", t.model(b))
    # an empty car of the host's streets in front of the full one: that one is free to take
    x, y, _ = t.at(driver)
    lua(driver, "T = world.spawnVehicle(%d, %f, %f, %f, 0)" % (SULTAN, x, y + 8.5, SPOT[2]))
    time.sleep(3)
    t.beside(b, driver, -1.8, 7.5)
    b.send("press F 200")
    waitFor(lambda: t.how(b) == "car", 8)
    check(t.all_how() == ["car", "ride", "car"] and t.model(b) == SULTAN, "an empty car next to it can be taken: %s, %d" % (" / ".join(t.all_how()), t.model(b)))
    lua(b, "V = player.vehicle()")
    t.foot(b)
    lua(driver, "pcall(world.deleteVehicle, T) T = nil")
    time.sleep(2)
    t.beside(b, driver, -1.8)
    b.send("press F 3000")
    time.sleep(5)
    check(left_alone(), "the button held for three seconds: %s" % " / ".join(t.all_how()))
    check(t.full_lines(b) > before, "the third reads that the car is full")
    check(t.moves(b), "the third can walk")
    b.send("trainer weapon 22 100")
    time.sleep(1.5)
    b.send("key Ctrl down")
    check(waitFor(lambda: int((field(driver, "g2") or "0,0,0,0").split(",")[3]) & 1, 6), "and shoot")
    b.send("key Ctrl up")
    time.sleep(1.5)
    check(left_alone(), "the other two sit there as before")
    t.foot(b)
    lua(b, "T = world.spawnVehicle(400, %f, %f, %f, 0)" % (SPOT[0] - 9, SPOT[1] + 16, SPOT[2]))
    time.sleep(2)
    b.send("press F 200")
    check(waitFor(lambda: t.how(b) == "car", 10), "and get into another car")
    t.foot(b)
    lua(b, "world.deleteVehicle(T) T = nil")

    for k in range(3):
        if t.how(a) == "ride":
            a.send("press F 200")
        if t.how(b) == "ride":
            b.send("press F 200")
        waitFor(lambda: t.all_how() == ["car", "foot", "foot"], 8)
        t.beside(a, driver, 2.5)
        t.beside(b, driver, -2.5)
        together(*[lambda g=g: g.send("press F 200") for g in (a, b)])
        time.sleep(6)
        ways = t.all_how()
        check(sorted(ways[1:]) == ["foot", "ride"], "the last seat for two at once, try %d: %s" % (k + 1, " / ".join(ways)))
        said = [t.p.sees(driver, t.number(g)) for g in (a, b)]
        check(said == ways[1:], "and the driver's game says the same: %s" % " / ".join(said))
        out = b if ways[1] == "ride" else a
        check(t.p.sees(out, t.number(a if out is b else b)) == "ride", "and the other one's: the friend sits there")
        check(t.moves(out), "the one without a seat can walk")

    sits, stands = (a, b) if t.how(a) == "ride" else (b, a)
    sits.send("press F 200")
    check(waitFor(lambda: t.how(sits) == "foot", 8), "the passenger gets out")
    t.foot(sits)
    check(t.board(stands, driver), "and the other one gets the seat")
    sits, stands = stands, sits
    sits.send("net leave")
    time.sleep(3)
    check(t.how(sits) == "foot", "a passenger leaves the game: on the street")
    check(t.moves(sits), "and can walk")
    check(t.board(stands, driver), "and the seat is free for the next")
    sits.send("net join %s ABCD2345" % ADDRESS)
    check(waitFor(lambda: "joined id=" in sits.send("net"), 15), "the one who left is back")
    t.foot(sits)
    # the passengers stay when the driver gets out ("Who sits where")
    ways, end = [], time.time() + 8
    driver.send("press F 200")
    check(waitFor(lambda: t.how(driver) == "foot", 8), "the driver gets out")
    while time.time() < end:
        ways.append(t.how(stands))
        time.sleep(0.3)
    check(set(ways) == {"ride"}, "the passenger stays in, all the time: %s" % " ".join(ways))
    check(t.p.sees(driver, t.number(stands)) == "ride", "and the driver's game says the same: %s" % t.p.sees(driver, t.number(stands)))
    driver.send("press F 200")
    check(waitFor(lambda: t.how(driver) == "car" and t.p.sees(stands, t.number(driver)) == "car", 12) and t.how(stands) == "ride",
          "the driver gets in again, the passenger still sits there: %s" % " / ".join(t.all_how()))
    driver.send("press F 200")
    waitFor(lambda: t.how(driver) == "foot", 8)
    time.sleep(4)
    stands.send("press F 200")
    check(waitFor(lambda: t.how(stands) == "foot", 8) and t.moves(stands), "without a driver the passenger can get out and walk")
    t.well("two-seater")

    def back(g):
        g.send("net join %s ABCD2345" % ADDRESS)
        return check(waitFor(lambda: "joined id=" in g.send("net"), 15), "the driver is back")

    def has_it(g):  # sits in a passenger seat of a car that is this game's own
        return t.how(g) == "car" and field(g, "seat") not in ("", "0")

    # the driver's game is gone: the car is the first passenger's ("Who sits where")
    t.drive(a, INFERNUS)
    check(t.board(driver, a), "a guest drives, the host rides along")
    a.send("net leave")
    check(waitFor(lambda: has_it(driver), 12) and t.model(driver) == INFERNUS, "the driver leaves the game: the passenger sits in the car, which is theirs now")
    lua(driver, "V = player.vehicle()")
    back(a)
    check(waitFor(lambda: t.how(driver) == "ride" and t.p.sees(driver, t.number(a)) == "car" and t.p.sees(a, 0) == "ride", 15),
          "both in one car again: %s" % " / ".join(t.all_how()))
    a.send("net leave")
    check(waitFor(lambda: has_it(driver), 12), "the driver leaves the game once more")
    lua(driver, "V = player.vehicle()")
    driver.send("press F 200")
    check(waitFor(lambda: t.how(driver) == "foot", 8) and t.moves(driver), "the passenger can get out and walk")
    back(a)
    t.well("driver gone")

    t.drive(a, SULTAN)
    check(t.board(driver, a) and t.board(b, a, -2.5), "a guest drives, the host and a friend ride along")
    a.send("net leave")
    check(waitFor(lambda: has_it(driver) and t.how(b) == "ride", 15), "the driver leaves the game: the car is the first passenger's, the other one sits in it again: %s" % " / ".join(t.all_how()))
    check(waitFor(lambda: t.p.sees(driver, t.number(b)) == "ride" and t.p.sees(b, 0) == "car", 8), "and both see it so")
    lua(driver, "V = player.vehicle()")
    t.foot()
    back(a)
    t.well("two passengers, driver gone")

    t.drive(driver, SULTAN)
    check(t.board(a, driver) and t.board(b, driver, -2.5), "four-seater: all three")
    time.sleep(2)
    seats = [field(g, "seat") for g in (a, b)]
    check(len(set(seats)) == 2 and "0" not in seats, "everybody in a seat of their own: %s" % " and ".join(seats))
    check(all(t.p.sees(g, t.number(o)) == ("car" if o is driver else "ride") for g in t.games for o in t.games if o is not g), "and everybody sees it so")
    t.well("four-seater")

    t.drive(driver, INFERNUS)
    lua(driver, "T = world.spawnPed(7, 4, %f, %f, %f)" % (SPOT[0] + 20, SPOT[1] + 20, SPOT[2]))
    time.sleep(1)
    lua(driver, "game.native(0x0430, T, player.vehicle(), 0)")
    time.sleep(2)
    check(not t.board(a, driver) and t.how(a) == "foot", "one of the game's own people has the seat: no place for a friend")
    check(t.moves(a), "who can walk")
    lua(driver, "world.deletePed(T) T = nil")
    time.sleep(2)
    check(t.board(a, driver), "the seat is empty again: the friend gets in")
    t.well("somebody's seat")


def out(t):
    """a passenger who presses the button again and again gets out, standing and driving"""
    check = t.check
    driver, a, _ = t.games

    def presses(key, times, every):
        for _ in range(times):
            a.send("press %s 120" % key)
            if t.how(a) == "foot":
                return
            time.sleep(every)

    for name, moving in (("standing", False), ("driving", True)):
        t.drive(driver, SULTAN)
        if not check(t.board(a, driver), "out, %s: a friend rides along" % name):
            continue
        time.sleep(1)
        if moving:
            driver.send("key W down")
            time.sleep(2)
        start = time.time()
        presses("F", 12, 0.5)
        check(waitFor(lambda: t.how(a) == "foot", 2), "out, %s: pressed twice a second, the passenger is out after %.1f s" % (name, time.time() - start))
        if moving:
            driver.send("key W up")
        time.sleep(2)
        check(t.how(a) == "foot" and t.p.sees(driver, t.number(a)) == "foot", "out, %s: and stays out, in both games" % name)
        check(t.moves(a), "out, %s: and can walk" % name)
        t.foot()
    t.well("out")


def cinema(t):
    check = t.check
    driver, a, b = t.games
    n = t.number(driver)

    def zoom(g, to=None):
        if to is not None:
            g.send("poke 0x%x %s" % (ZOOM, struct.pack("<I", to).hex()))
        return struct.unpack("<I", guest_bytes(g, ZOOM, 4))[0]

    def tells():
        return (field(driver, "cinema") or "0").split(",")[0] == "1"

    def follows(g):
        return (field(g, "cinema") or "0,0").split(",")[1] != "0"

    def seen(g):
        """the camera from the middle of the driver's car, the way it looks, and when (ms, the computer's clock): all of one frame"""
        r = g.send("net")
        cam = [float(v) for v in re.search(r" cam=(\S+)", r).group(1).split(",")]
        here = parse_net(r)
        car = here["me"] if g is driver else here["others"].get(n)
        return [cam[1 + k] - car[1 + k] for k in range(3)], cam[4:7], here["t"]

    def apart():
        """how far each passenger's camera is from the driver's (m), and how much of the way they look is the same (1: all). None: a game
        answered late, and the camera has moved on since; that says nothing about the picture"""
        got = {}
        together(*[lambda g=g: got.__setitem__(g, seen(g)) for g in t.games])
        times = [got[g][2] for g in t.games]
        if max(times) - min(times) > 100:
            return None
        (at, way, _), out = got[driver], []
        for g in (a, b):
            off = sum((x - y) ** 2 for x, y in zip(got[g][0], at)) ** 0.5
            out.append((off, sum(x * y for x, y in zip(got[g][1], way))))
        return out

    def same(seconds, metres, share):
        """share of the looks at which both passengers have the driver's picture; around a cut one is a moment behind"""
        good, looks, late, start = 0, 0, 0, time.time()
        # on a slow computer one look takes seconds: it goes on until there are enough to judge by
        while time.time() < start + seconds or (looks < 6 and time.time() < start + 60):
            now = apart()
            if now is None:
                late += 1
                continue
            looks += 1
            if all(off < metres and turn > 0.9 for off, turn in now):
                good += 1
            else:
                print("     look %d, %.1f s: %s" % (looks, time.time() - start, ", ".join("%.2f m apart, way %.3f" % one for one in now)))
            time.sleep(0.15)
        return check(looks > 5 and good >= share * looks, "cinema: both see the driver's picture in %d of %d looks (%d more were not of one moment)" % (good, looks, late))

    zoom(driver, 2)
    t.drive(driver, SULTAN)
    zoom(a, 0), zoom(b, 3)
    if not check(t.board(a, driver) and t.board(b, driver, -2.5), "cinema: two friends in the driver's car: %s" % " / ".join(t.all_how())):
        return t.foot()  # nothing below means anything then
    time.sleep(2)
    check(not tells() and not follows(a) and not follows(b), "cinema: off, everybody has a view of their own")
    zoom(driver, 5)
    check(waitFor(tells, 5) and waitFor(lambda: follows(a) and follows(b), 3), "cinema: the driver switches it on, both follow")
    same(8, 1.0, 0.8)
    check(zoom(a) == 2 and zoom(b) == 3, "cinema: who sat behind the bumper sees the car: %d, %d" % (zoom(a), zoom(b)))
    driver.send("key W down")
    same(6, 4.0, 0.7)
    driver.send("key W up")
    zoom(driver, 2)
    check(waitFor(lambda: not tells() and not follows(a) and not follows(b), 5), "cinema: the driver switches it off, so it is for both")
    check(waitFor(lambda: zoom(a) == 0 and zoom(b) == 3, 3), "cinema: and each has the view they had chosen: %d, %d" % (zoom(a), zoom(b)))
    zoom(a, 5)
    time.sleep(2)
    check(not follows(b) and not tells(), "cinema: a passenger's own is only theirs")
    zoom(driver, 5)
    check(waitFor(lambda: follows(a), 5), "cinema: on again")
    a.send("press F 200")
    check(waitFor(lambda: t.how(a) == "foot" and not follows(a), 8) and follows(b), "cinema: who gets out has their own camera, the other one goes on")
    zoom(a, 2)
    t.foot(a)  # not in the way of the driver's door
    driver.send("press F 200")
    check(waitFor(lambda: t.how(driver) == "foot", 12), "cinema: the driver gets out: %s" % " / ".join(t.all_how()))
    check(waitFor(lambda: not follows(b), 3), "cinema: and it is over for the one who stays in: %s, %s" % (field(driver, "cinema"), field(b, "cinema")))
    zoom(driver, 2)
    t.well("cinema")


CASES = (("radio", radio), ("full", full), ("out", out), ("cinema", cinema))


def main():
    ap = gamectl.hidden_parser(__doc__, 48010, keep=True, save="outside")
    ap.add_argument("--link", type=int, nargs=3, metavar=("DELAY", "JITTER", "LOSS"))
    ap.add_argument("--only", help="the cases to run: " + ", ".join(n for n, _ in CASES))
    a = ap.parse_args()
    only = [n.strip() for n in a.only.split(",")] if a.only else [n for n, _ in CASES]
    check = gamectl.Checks()
    mod = target_mod(os.path.join(a.data if os.access(a.data, os.W_OK) else ".", "..", "seats_mod"))
    games = [gamectl.HiddenGame(a.exe, a.iso, a.data, a.port + i, mods=[mod], keep=a.keep, prefix="seats_%d_" % i, save=a.save) for i in range(3)]
    t = Party(games, check)
    try:
        together(*[g.boot for g in games])
        for g in games:
            g.run("trainer god 1", "trainer neverwanted 1", "trainer weather 1", "trainer time 12 0 freeze", "density 0 0")
        games[0].send("net host %s ABCD2345" % ADDRESS)
        for g in games[1:]:
            g.send("net join %s ABCD2345" % ADDRESS)
        if not check(waitFor(lambda: all("players=7 " in g.send("net") for g in games), 40), "three games are in one session"):
            return 1
        if a.link:
            for g in games:
                g.send("net link %d %d %d" % tuple(a.link))
        t.foot()
        for name, case in CASES:
            if name in only:
                case(t)
    finally:
        for g in games:
            g.close()
    print("%d failed" % len(check.fails))
    return 1 if check.fails else 0


if __name__ == "__main__":
    sys.exit(main())
