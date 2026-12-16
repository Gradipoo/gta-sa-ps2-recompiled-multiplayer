#!/usr/bin/env python3
"""Multiplayer where it can go wrong, with two real hidden games (docs/MULTIPLAYER.md): vehicles without a passenger seat, an explosion with a
passenger, a friend's bike, two who want the same car, boats, aircraft and water, deaths, the pause menu, a loaded save, houses, a shop, parts of the map that one player has not opened yet, somebody who vanishes without
a goodbye.

    python3 tools/net_hard_check.py --exe build/sa --iso GAME.iso --data EMPTY_FOLDER [--only NAME,NAME]

Two computers: start a game with PS2X_HIDDEN=1 and a loaded save on the other one, bring its control port here (`ssh -L 47999:127.0.0.1:47615 PC`)
and add --guest 47999 --address THIS_COMPUTER:7795. That game is the guest then.

After every case both games must still run, and the two players must see each other where they are. Exits non-zero when not.
"""
import math
import os
import re
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402
from mission_start_check import STOP, guest_bytes  # noqa: E402
from net_echo_check import VEHICLE_POOL, VEHICLE_SIZE  # noqa: E402
from net_live_check import parse_net  # noqa: E402
from net_play_check import field, together, waitFor  # noqa: E402
from save_keep_check import save_into_slot_2, saved_bytes  # noqa: E402
from save_probe import parse_save  # noqa: E402

STATS_BLOCK, STATS_OPEN = 16, 82 * 4 + (181 - 120) * 4  # in a save: 82 numbers with a fraction, then the whole ones from stat 120 on
IPL_BLOCK = 21  # one byte for each group of map objects, from group 1 on
ONMISSION = 1636  # the script's "a mission is on"
PLACE = (1440.0, -1728.0, 13.6)  # the pavement at Pershing Square


class Elsewhere:
    """a game that runs already, on another computer"""
    log_path = None

    def __init__(self, port):
        self.port = port

    def send(self, command, timeout=70.0):
        return gamectl.send(command, self.port, timeout)

    def run(self, *commands):
        return [self.send(c) for c in commands][-1]

    def boot(self):
        if not gamectl.available(self.port):
            sys.exit("error: no game answers on port %d" % self.port)

    def close(self):
        self.send("net leave")


def inMenu(g):
    return "menu=0" not in g.send("ctx")


def closeMenu(g):
    """the key is not taken at every moment, and sent once too often it opens the menu again: look first"""
    for _ in range(12):
        time.sleep(0.6)
        if not inMenu(g):
            time.sleep(0.6)
            if not inMenu(g):
                return True
        g.send("press Escape 100")
    return False


def stopped(g):
    if not g.log_path:
        return not gamectl.available(g.port)
    return any(STOP.search(line) for line in open(g.log_path, errors="replace"))


class Pair:
    def __init__(self, games, check, address="127.0.0.1:7795"):
        self.games, self.check, self.case, self.address = games, check, "", address
        self.host, self.guest = games
        self.seat = 1  # the guest's: another one when it is back before its old seat is free again (3 s)

    def say(self, ok, text):
        return self.check(ok, "%-12s %s" % (self.case + ":", text))

    def how(self, g):
        """foot, car or ride; "" while the player is not in the world"""
        here = parse_net(g.send("net"))
        if not here:  # not connected: ask the trainer
            at = self.status(g, "veh")
            return "car" if at.strip("0") else "foot" if at else ""
        return here["me"][0] if here["me"] else ""

    def status(self, g, name):
        m = re.search(r"\b%s=(\S+)" % name, g.send("trainer status"))
        return m.group(1) if m else ""

    def sees(self, g, other):
        """how `g` has the other player: foot, car, ride, away or \"\""""
        here = parse_net(g.send("net"))
        o = here["others"].get(other) if here else None
        return o[0] if o else ""

    def vehicle(self, g):
        """the script handle of the car the player sits in"""
        v = int(self.status(g, "veh") or "0", 16)
        if not v:
            return 0
        pool = struct.unpack("<I", guest_bytes(g, VEHICLE_POOL, 4))[0]
        first, flags, _ = struct.unpack("<3I", guest_bytes(g, pool, 12))
        slot = (v - first) // VEHICLE_SIZE
        return slot << 8 | guest_bytes(g, flags + slot, 1)[0]

    def home(self):
        """both on foot, well, next to each other"""
        for k, g in enumerate(self.games):
            waitFor(lambda: self.how(g), 40)
            if self.how(g) != "foot":
                g.send("press F 200")
                if not waitFor(lambda: self.how(g) == "foot", 5):
                    g.send("native 0362 1 %ff %ff %ff" % (PLACE[0] + 4 * k, PLACE[1], PLACE[2]))
            g.send("trainer tp %f %f %f" % (PLACE[0] + 4 * k, PLACE[1], PLACE[2]))
        waitFor(lambda: self.sees(self.host, self.seat) == self.sees(self.guest, 0) == "foot", 20)

    def drive(self, model):
        self.host.send("trainer veh %d drive" % model)
        waitFor(lambda: self.how(self.host) == "car", 8)
        return waitFor(lambda: self.sees(self.guest, 0) == "car", 12)

    def board(self):
        """the guest walks up to the host's car and presses the button; True when they sit in it"""
        x, y, z = parse_net(self.host.send("net"))["me"][1:4]
        for _ in range(3):
            self.guest.send("trainer tp %f %f %f" % (x + 2.5, y + 1.0, z + 0.3))
            time.sleep(2)
            here = parse_net(self.guest.send("net"))
            if here and here["me"] and math.dist(here["me"][1:4], (x, y, z)) < 5:  # so close to a bus it can be pushed away
                break
        self.guest.send("press F 200")
        return waitFor(lambda: self.how(self.guest) == "ride", 4)

    def well(self):
        """after a case: both run and see each other"""
        if not self.say(not any(stopped(g) for g in self.games), "both games still run"):
            return False
        self.home()
        return self.say(self.sees(self.host, self.seat) == self.sees(self.guest, 0) == "foot", "and the two see each other")


def seats(p):
    for name, model, room in (("tank", 432, False), ("bicycle", 481, False), ("RC car", 441, False), ("quad", 471, True), ("motorbike", 522, True), ("helicopter", 487, True), ("bus", 431, True)):
        p.drive(model)
        p.say(p.board() == room, "%s: %s" % (name, "the friend rides along" if room else "no seat, so nobody gets in"))
        p.home()


def explosion(p):
    p.drive(560)
    if not p.say(p.board(), "the guest sits in the host's car"):
        return
    for g in p.games:
        g.send("trainer god 0")
    p.host.send("native 020B %d" % p.vehicle(p.host))
    p.say(waitFor(lambda: float(p.status(p.guest, "hp") or 100) <= 0 or p.how(p.guest) == "", 8), "the car explodes in both games: the passenger dies too")
    p.say(waitFor(lambda: all(p.how(g) == "foot" and float(p.status(g, "hp") or 0) > 50 for g in p.games), 40), "both wake up at the hospital")
    for g in p.games:
        g.send("trainer god 1")


def death(p):
    p.guest.send("trainer god 0")
    p.guest.send("native 0223 1 0")
    p.say(waitFor(lambda: "p1=" not in p.host.send("net") or p.sees(p.host, p.seat) != "foot" or p.status(p.guest, "hp") == "0", 8), "the guest dies")
    p.say(waitFor(lambda: p.how(p.guest) == "foot" and float(p.status(p.guest, "hp") or 0) > 50, 40), "and comes back")
    p.guest.send("trainer god 1")


def jack(p):
    """the button next to a friend's bike or tank must not throw the friend off"""
    for model in (481, 432, 522):
        p.drive(model)
        before = p.vehicle(p.host)
        p.board()
        p.guest.send("press F 200")
        time.sleep(5)
        p.say(p.how(p.host) == "car" and p.vehicle(p.host) == before, "model %d: the host keeps it" % model)
        p.say(waitFor(lambda: p.sees(p.guest, 0) == "car", 8), "model %d: and the guest still sees the host on it" % model)
        p.say(p.how(p.guest) != "car", "model %d: and the guest did not get onto it" % model)  # it did on the bicycle, and died when that went away
        picture = re.search(r"\bg0=\d+,(\d+)", p.guest.send("net"))
        p.guest.send("native 036A 1 %s" % picture.group(1))  # the game's own way onto it, when it was not called off in time
        time.sleep(3)
        p.say(p.how(p.guest) == "foot" and float(p.status(p.guest, "hp") or 0) > 50, "model %d: put at the wheel by force, the guest stands beside it again" % model)
        p.say(p.how(p.host) == "car" and waitFor(lambda: p.sees(p.guest, 0) == "car", 8), "model %d: and the host sits there in both games" % model)
        p.home()


def pause(p):
    p.drive(567)
    p.board()
    p.host.send("press Escape 100")  # the driver looks at the map
    time.sleep(16)
    p.say(p.how(p.guest) == "ride" and p.sees(p.guest, 0) == "car", "the driver is in the menu for 16 s: the passenger still sits in the car")
    p.say("streets=own" in p.guest.send("net"), "and makes the traffic meanwhile")
    closeMenu(p.host)
    time.sleep(3)
    p.say(p.how(p.guest) == "ride" and p.sees(p.host, p.seat) == "ride", "back in the game, both still sit there")
    p.home()
    p.guest.send("press Escape 100")
    p.say(waitFor(lambda: inMenu(p.guest), 5), "the guest is in the pause menu")
    time.sleep(14)  # longer than the silence that ends a connection
    p.say("p1=" in p.host.send("net") or "players=3" in p.host.send("net"), "14 s in the pause menu: still connected")
    p.say(p.sees(p.host, p.seat) == "foot", "and the host sees the guest stand there")
    closeMenu(p.guest)


def load(p):
    """the guest loads a save from the pause menu: another place in the same session"""
    p.guest.send("press Escape 100")
    waitFor(lambda: inMenu(p.guest), 5)
    time.sleep(1)
    for key in ("Left", "Left", "Return", "Return", "Return", "Up", "Return"):  # Game > Load game > the first one > Yes
        p.guest.send("press %s 120" % key)
        time.sleep(1.5)
    x = parse_net(p.host.send("net"))["me"][1]
    p.say(waitFor(lambda: not inMenu(p.guest) and p.how(p.guest) == "foot" and abs(parse_net(p.guest.send("net"))["me"][1] - x) > 100, 60), "the guest is where the save was made")
    p.say("joined" in p.guest.send("net") and "players=3" in p.host.send("net"), "and still connected")
    p.say(waitFor(lambda: "locked=1" in p.guest.send("net"), 10), "missions stay closed")


def house(p):
    for g in p.games:
        g.send("trainer tp 2496 -1692 1014.7 3")  # CJ's house
    p.say(waitFor(lambda: p.sees(p.host, p.seat) == p.sees(p.guest, 0) == "foot", 20), "both in the same house: they see each other")
    p.guest.send("trainer tp %f %f %f 0" % PLACE)
    p.say(waitFor(lambda: p.sees(p.host, p.seat) == p.sees(p.guest, 0) == "away", 20), "one goes out: they do not")
    p.host.send("trainer tp %f %f %f 0" % PLACE)
    time.sleep(3)


def shop(p):
    """Binco in Ganton, through the door: both in there, one goes out again"""
    def inside(g):
        return height(g) > 900

    def through(g, want):
        """south, through the door: turned that way, with the camera behind, as the keys go by the camera"""
        for _ in range(6):
            g.run("native 0173 1 180f", "native 0373")
            time.sleep(0.5)
            g.send("press W 600")
            if waitFor(lambda: inside(g) == want, 2.5):
                time.sleep(4)  # the picture is back, and the door takes somebody again
                return

    for g in p.games:
        g.send("native 07FB CSCHP 1")  # open for everybody in this run
        g.send("trainer time 12 0")
        g.send("trainer tp 2244.5 -1662 15.5 0")
        time.sleep(3)
        through(g, True)
        p.say(inside(g), "walks in")
    p.say(waitFor(lambda: p.sees(p.host, p.seat) == p.sees(p.guest, 0) == "foot", 20), "both in the same shop: they see each other")
    through(p.guest, False)
    p.say(not inside(p.guest) and inside(p.host), "the guest walks out alone, the host stays inside")
    p.say(waitFor(lambda: p.sees(p.host, p.seat) == p.sees(p.guest, 0) == "away", 20), "and they do not see each other then")


def height(g):
    m = re.search(r"pos=\S+?,\S+?,([-\d.]+)", g.send("trainer status"))
    return float(m.group(1)) if m else 0.0


def roadblocks(g, slot):
    """what a save says: the two groups of roadblocks, how much of the map is open, is a mission on"""
    name = next(n for n in saved_bytes(g) if n.startswith("%d " % slot))
    data = saved_bytes(g)[name]
    info = parse_save(data)
    groups = [int(n) for n in re.findall(r"BARRIERS\d=(\d+)", g.send("net map"))]
    _, at, _ = info["blocks"][IPL_BLOCK]
    space = info["blocks"][1][1] + 5 + 4
    stats = info["blocks"][STATS_BLOCK][1] + 5
    return [data[at + 8 + n] for n in groups], struct.unpack_from("<i", data, stats + STATS_OPEN)[0], struct.unpack_from("<i", data, space + ONMISSION)[0]


def whole_map(p):
    """the rule "Whole map open": a friend with the story's first part only comes along, and nothing of it stays"""
    def state(g):
        return g.send("net map")

    def taken(g):
        return state(g).count("gone,taken") == 2

    def back(g):
        return state(g).count("there,own") == 2

    def stars(g):
        return int(p.status(g, "wanted") or 0)

    def there(g, at=(-1990.0, 140.0, 28.0)):
        g.send("trainer tp %f %f %f 0" % at)

    if not p.say("stat=0" in state(p.guest), "the guest's story has opened nothing yet"):
        return
    p.host.send("native 0629 181 4")  # a host who has been everywhere
    for name in ("BARRIERS1", "BARRIERS2"):
        p.host.send("native 0777 %s" % name)
    p.host.send("native 01EB 0f")  # no traffic
    for g in p.games:
        g.send("trainer neverwanted 0")
    p.say(waitFor(lambda: taken(p.guest), 10), "the guest's roadblocks are gone")
    for g in p.games:
        there(g, (125.0, -1538.0, 8.0))  # the bridge from Rodeo to Flint County: a concrete wall in the guest's story
    time.sleep(4)
    p.drive(567)
    p.say(p.board(), "the guest rides along")
    for _ in range(4):  # nobody steers: traffic or a pier may stop the car
        p.host.send("trainer tp 100 -1531 7")
        time.sleep(1)
        p.host.send("native 0175 %d 84f" % p.vehicle(p.host))
        for _ in range(3):
            p.host.send("press W 3000")
            time.sleep(3)
            if "closed=1" in state(p.guest):
                break
        if "closed=1" in state(p.guest):
            break
    p.host.send("native 01EB 1f")
    p.say(p.how(p.guest) == "ride" and "closed=1" in state(p.guest), "and they drive over the bridge into the part that is closed for the guest")
    time.sleep(8)
    p.say(stars(p.guest) == 0, "no police there")
    p.guest.send("press F 200")
    p.say(waitFor(lambda: p.how(p.guest) == "foot", 8), "the guest gets out")
    if isinstance(p.guest, gamectl.HiddenGame):
        before = roadblocks(p.guest, 1)
        save_into_slot_2(p.guest, None)
        p.say(roadblocks(p.guest, 2) == before == ([1, 1], 0, 0), "a save made there has the roadblocks, the closed map and no mission, as before")
    p.host.send("net rules 0")
    p.say(waitFor(lambda: "open=0" in state(p.guest), 5), "the host turns the rule off")
    time.sleep(6)
    p.say(stars(p.guest) == 0 and taken(p.guest), "no police for a while, and the way back is free")
    p.host.send("net rules 4")
    p.say(waitFor(lambda: "open=1" in state(p.guest), 5), "and on again")
    p.host.send("net leave")
    p.say(waitFor(lambda: p.guest.send("net").startswith("ok off"), 12), "the host ends the game there")
    time.sleep(6)
    p.say(stars(p.guest) == 0 and taken(p.guest), "the guest has time to drive back")
    there(p.guest, PLACE)
    p.say(waitFor(lambda: back(p.guest), 25), "home again: the roadblocks stand as before")
    there(p.guest)
    p.say(waitFor(lambda: stars(p.guest) == 4, 15), "and without the others the police come there, as ever")
    p.guest.send("trainer neverwanted 1")
    there(p.guest, PLACE)
    time.sleep(3)
    p.host.send("trainer neverwanted 1")
    connect(p)


def driver_goes(p):
    p.drive(567)
    p.say(p.board(), "the guest sits in the host's car")
    p.host.send("net leave")
    p.say(waitFor(lambda: p.how(p.guest) in ("foot", "") and p.guest.send("net").startswith("ok off"), 12), "the host ends the game: the guest stands in the street")
    p.say(p.status(p.guest, "veh").strip("0") == "", "and sits in nothing")
    connect(p)


def connect(p):
    p.host.send("net host %s ABCD2345" % p.address)
    p.guest.send("net join %s ABCD2345" % p.address)
    return p.say(waitFor(lambda: "joined id=1" in p.guest.send("net"), 12), "connected")


def same_car(p):
    """both press the button next to the same car at the same moment: one has it, and the other does not sit in a second one"""
    for k in range(4):
        p.drive(411)
        p.host.send("press F 200")  # out: the car stands there for anybody
        waitFor(lambda: p.how(p.host) == "foot", 6)
        time.sleep(2)
        x, y, z = parse_net(p.host.send("net"))["me"][1:4]
        p.guest.send("trainer tp %f %f %f" % (x, y - 1.5, z + 0.3))
        time.sleep(2.5)
        together(*[lambda g=g: g.send("press F 200") for g in p.games])
        time.sleep(7)
        mine = [p.how(g) for g in p.games]
        p.say(waitFor(lambda: p.sees(p.guest, 0) == p.how(p.host) and p.sees(p.host, p.seat) == p.how(p.guest), 8), "try %d: %s, and both games say the same" % (k + 1, " / ".join(mine)))
        p.home()


def air_and_water(p):
    for name, model, at in (("boat", 446, (720.0, -1960.0, 1.0)), ("aeroplane", 593, (1440.0, -1728.0, 260.0)), ("helicopter", 487, (1440.0, -1728.0, 160.0))):
        for g in p.games:
            g.send("trainer tp %f %f %f" % (at[0], at[1], at[2]))
        p.host.send("trainer veh %d drive" % model)
        p.say(waitFor(lambda: p.how(p.host) == "car" and p.sees(p.guest, 0) == "car", 15), "%s: the friend sees it" % name)
        p.home()
    for g in p.games:
        g.send("trainer tp 720 -1960 0.5")
    time.sleep(8)
    p.say(p.sees(p.host, p.seat) == p.sees(p.guest, 0) == "foot", "both swim: they see each other")


def vanish(p):
    """the line is cut: the host drops the guest, who looks for the host and is back by itself when the line is"""
    p.drive(567)
    p.board()
    p.guest.send("net link 0 0 100")
    p.host.send("net link 0 0 100")
    p.say(waitFor(lambda: "players=1 " in p.host.send("net"), 20), "no line: the host lets the guest go")
    p.say(waitFor(lambda: p.guest.send("net").startswith("ok looking"), 20), "the guest goes on alone and looks for the host")
    p.say(waitFor(lambda: p.how(p.guest) == "foot", 12) and " locked=0" in p.guest.send("net"), "it stands in the street, and missions are free")
    p.guest.send("net link 0 0 0")
    p.host.send("net link 0 0 0")
    p.say(waitFor(lambda: "joined id=" in p.guest.send("net"), 20), "the line is back: so is the guest")
    seat = re.search(r"joined id=(\d)", p.guest.send("net"))
    p.seat = int(seat.group(1)) if seat else p.seat


CASES = (("seats", seats), ("jack", jack), ("same car", same_car), ("air and water", air_and_water), ("explosion", explosion), ("death", death), ("pause", pause), ("load", load), ("house", house), ("shop", shop), ("whole map", whole_map), ("driver goes", driver_goes), ("vanish", vanish))


def main():
    ap = gamectl.hidden_parser(__doc__, 47880, keep=True, save="outside")
    ap.add_argument("--only", help="the cases to run: " + ", ".join(n for n, _ in CASES))
    ap.add_argument("--guest", type=int, help="the control port of a game that runs already: it is the guest")
    ap.add_argument("--address", default="127.0.0.1:7795", help="where the host listens")
    a = ap.parse_args()
    only = [n.strip() for n in a.only.split(",")] if a.only else [n for n, _ in CASES]
    check = gamectl.Checks()
    games = [gamectl.HiddenGame(a.exe, a.iso, a.data, a.port + i, keep=a.keep, prefix="net_hard_%d_" % i, save=a.save) for i in range(1 if a.guest else 2)]
    games += [Elsewhere(a.guest)] if a.guest else []
    p = Pair(games, check, a.address)
    try:
        together(*[g.boot for g in games])
        for g in games:
            g.run("trainer god 1", "trainer neverwanted 1", "trainer weather 1")
        p.case = "start"
        connect(p)
        p.home()
        for name, case in CASES:
            if name in only:
                p.case = name
                case(p)
                if not p.well():
                    break
    finally:
        for g in games:
            g.close()
    print("%d failed" % len(check.fails))
    return 1 if check.fails else 0


if __name__ == "__main__":
    sys.exit(main())
