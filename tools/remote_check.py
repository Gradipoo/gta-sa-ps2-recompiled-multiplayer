#!/usr/bin/env python3
"""Remote-controlled vehicles with the keyboard, the mouse, a controller and the touch buttons, in one hidden game.

    python3 tools/remote_check.py --exe build/sa --iso DISC.iso --data DIR [--only toys,plane]

toys     each toy handed over by the script command (046E): right buttons, it moves, and CJ walks again afterwards
load     a quick save loaded while a toy is remote-controlled: CJ walks, no toy left
plane    "Supply Lines": take-off and climb with the keyboard, a controller and the touch buttons; roll, rudder, guns;
         the nose rises as far at 120 fps as at 30; an aborted mission leaves CJ walking
heli     "New Model Army": the helicopter climbs and tilts
minigun  "Air Raid": the mouse aims the gun CJ is fixed to
Exit 0: all passed.
"""
import math
import os
import re
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402

REMOTE = 0x7095D0 + 0xAC  # the player's remote-controlled vehicle
MATRIX, SPEED, GUN_TIME = 0x14, 0x44, 0x4DC
TOYS = {441: "car", 464: "aircraft", 465: "aircraft", 501: "aircraft", 564: "car", 594: "car"}
RUNWAY = (-1400.0, -60.0, 14.2)  # the San Fierro airport
AIR_RAID, SUPPLY_LINES, NEW_MODEL_ARMY = 72, 73, 74
MENU_MODE = 0x700B40 + 0x6E  # a scene or the game's wide-screen bars


class Toy:
    """what the checks read and press"""

    def __init__(self, game):
        self.g = game

    def send(self, command):
        return self.g.send(command)

    def read(self, address, size):
        return bytes.fromhex("".join(self.send("peek 0x%x %d" % (address, size)).split()[1:]))

    def vehicle(self):
        return struct.unpack("<I", self.read(REMOTE, 4))[0]

    def context(self):
        return self.send("ctx").split()[1]

    def pose(self):
        """x, y, z in metres; nose up, right wing down in degrees; heading"""
        v = self.vehicle()
        if not v:
            return None
        m = struct.unpack("<16f", self.read(struct.unpack("<I", self.read(v + MATRIX, 4))[0], 64))
        return m[12], m[13], m[14], math.degrees(math.asin(max(-1.0, min(1.0, m[6])))), math.degrees(math.atan2(-m[2], m[10])), \
            math.degrees(math.atan2(-m[4], m[5]))

    def place(self, x, y, z, speed):
        """level, heading west, at `speed` m/s"""
        v = self.vehicle()
        m = struct.unpack("<I", self.read(v + MATRIX, 4))[0]
        self.send("poke 0x%x %s" % (m, struct.pack("<16f", 0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, x, y, z, 0).hex()))
        self.send("poke 0x%x %s" % (v + SPEED, struct.pack("<6f", -speed / 50, 0, 0, 0, 0, 0).hex()))

    def hold(self, key, seconds):
        self.send("key %s down" % key)
        time.sleep(seconds)
        self.send("key %s up" % key)

    def walks(self):
        """CJ on foot, with the keys for it: W is the stick, not Cross"""
        if not gamectl.until(lambda: self.context() == "foot" and not self.vehicle(), 20):
            return False
        self.send("key W down")
        time.sleep(0.3)
        pad = self.send("pad").split()
        self.send("key W up")
        return pad[1] == "foot" and pad[2] == "ffff"

    def quest(self, number, ready):
        self.send("trainer quest prereq %d" % number)
        self.send("trainer quest start %d" % number)
        end = time.time() + 150
        while time.time() < end:
            if ready():
                time.sleep(1)
                return True
            self.send("press ENTER 100")  # through the scenes
            time.sleep(1.5)
        return False

    def handed_over(self):
        return self.vehicle() != 0 and self.context() == "aircraft" and self.read(MENU_MODE, 2) == b"\0\0"

    def abort(self):
        self.send("trainer quest abort")
        time.sleep(6)


def hand_over(t, model, high=1.0):
    t.send("native 0247 %d" % model)
    time.sleep(2)
    t.send("native 046E 0 %.1ff %.1ff %.1ff 0.0f %d" % (RUNWAY[0], RUNWAY[1] + 6, RUNWAY[2] + high, model))
    return gamectl.until(t.vehicle, 5)


def toys(t, ok):
    t.send("trainer tp %f %f %f" % RUNWAY)
    time.sleep(8)
    for model, context in TOYS.items():
        if not ok(hand_over(t, model), "toy %d: handed over" % model):
            continue
        time.sleep(1)
        a = t.pose()
        t.send("key W down")
        time.sleep(2)
        pad = t.send("pad").split()
        if context == "aircraft":
            t.hold("DOWN" if model == 464 else "UP", 0.7)
        b = t.pose()
        t.send("key W up")
        ok(pad[1] == context and pad[2] == "bfff", "toy %d: W is the gas in the context %s (%s)" % (model, context, " ".join(pad[1:3])))
        ok(b and math.dist(a[:3], b[:3]) > 1, "toy %d: it moves" % model)
        t.send("native 04DB")
        ok(t.walks(), "toy %d: CJ walks afterwards" % model)


def load(t, ok):
    t.send("trainer tp %f %f %f" % RUNWAY)
    time.sleep(5)
    t.send("quicksave force 1")
    t.send("quicksave save")
    time.sleep(5)
    ok(hand_over(t, 464), "load: a toy is handed over")
    ok(t.send("quicksave load").startswith("ok"), "load: the quick save is loaded")
    time.sleep(12)
    ok(t.walks(), "load: CJ walks, no toy left")


def climb(t, gas, back, release):
    """metres gained in five seconds from level flight: gas held, the nose pulled up for one"""
    t.place(-2300, 129, 160, 12)
    gas()
    back()
    time.sleep(1)
    release()
    time.sleep(4)
    p = t.pose()
    return p[2] - 160 if p else -999


def plane(t, ok):
    if not ok(t.quest(SUPPLY_LINES, t.handed_over), "plane: \"Supply Lines\" hands it over"):
        return
    low = t.pose()[2]
    t.send("key W down")
    time.sleep(3.4)
    t.hold("DOWN", 1.0)
    time.sleep(2)
    p = t.pose()
    ok(p and p[2] > low + 4, "plane: takes off with W and Arrow down (%.1f m up)" % (p[2] - low if p else -1))
    nose = {}
    for cap in (30, 120):
        t.send("setting display.frame_cap %d" % cap)
        time.sleep(1.5)
        t.place(-2300, 129, 160, 12)
        time.sleep(0.2)
        t.hold("DOWN", 1.0)
        time.sleep(1.5)
        nose[cap] = t.pose()[3]
    t.send("setting display.frame_cap 60")
    ok(nose[30] > 40 and abs(nose[30] - nose[120]) < 10, "plane: the nose rises alike at 30 and 120 fps (%.0f, %.0f degrees)" % (nose[30], nose[120]))
    for key, what, part, sign in (("kp2", "keypad 2 lifts the nose", 3, 1), ("kp8", "keypad 8 lowers it", 3, -1), ("D", "D rolls right", 4, 1),
                                  ("A", "A rolls left", 4, -1), ("Q", "Q turns left", 5, 1), ("E", "E turns right", 5, -1)):
        t.place(-2300, 129, 160, 12)
        before = t.pose()[part]
        t.hold(key, 0.8)
        turned = (t.pose()[part] - before + 180) % 360 - 180
        ok(turned * sign > 5, "plane: %s (%.0f degrees)" % (what, turned))
    for button in ("MouseRight", "MouseLeft"):
        t.place(-2300, 129, 160, 12)
        seen = set()
        t.send("key %s down" % button)
        for _ in range(5):
            time.sleep(0.15)
            seen.add(t.read(t.vehicle() + GUN_TIME, 4))
        t.send("key %s up" % button)
        ok(len(seen) > 1, "plane: %s fires the guns" % button)
    t.send("key W up")
    up = climb(t, lambda: t.send("pad2 hold 1"), lambda: t.send("pad2 stick 0 1"), lambda: t.send("pad2 stick 0 0"))
    ok(up > 5, "plane: a controller climbs (%.1f m)" % up)
    t.send("pad2 off")
    t.send("touch on")
    time.sleep(1)
    ok("aircraft" in t.send("touch"), "plane: the touch buttons of an aircraft")

    def pull():
        t.send("touch down 2 @STICK")
        t.send("touch move 2 @STICK+0,60")
    up = climb(t, lambda: t.send("touch down 1 @CROSS"), pull, lambda: t.send("touch up 2 @STICK"))
    ok(up > 5, "plane: the touch buttons climb (%.1f m)" % up)
    t.send("touch up 1 @CROSS")
    t.send("touch auto")
    t.abort()
    ok(t.walks(), "plane: CJ walks after the mission is given up")


def heli(t, ok):
    if not ok(t.quest(NEW_MODEL_ARMY, t.handed_over), "helicopter: \"New Model Army\" hands it over"):
        return
    a = t.pose()
    t.hold("W", 3)
    b = t.pose()
    t.send("key W down")
    t.hold("UP", 1.5)
    c = t.pose()
    t.send("key W up")
    ok(b[2] > a[2] + 2, "helicopter: W climbs (%.1f m)" % (b[2] - a[2]))
    ok(c[3] < b[3] - 5, "helicopter: Arrow up tilts it forward (%.0f degrees)" % (c[3] - b[3]))
    t.abort()
    ok(t.walks(), "helicopter: CJ walks after the mission is given up")


def minigun(t, ok):
    def look():
        return [int(v) for v in re.search(r" a=(-?\d+) b=(-?\d+)", t.send("mlook")).groups()]
    if not ok(t.quest(AIR_RAID, lambda: " mode=45 " in t.send("mlook")), "minigun: \"Air Raid\" starts"):
        return
    time.sleep(2)  # the mission turns the gun first
    a = look()
    t.send("mouse rate 400 -200 800")
    time.sleep(1.2)
    b = look()
    ok(a[0] - b[0] > 200 and b[1] - a[1] > 100, "minigun: the mouse aims it (%d, %d)" % (b[0] - a[0], b[1] - a[1]))
    t.abort()
    ok(t.walks(), "minigun: CJ walks after the mission is given up")


PARTS = {"toys": toys, "load": load, "plane": plane, "heli": heli, "minigun": minigun}


def main():
    p = gamectl.hidden_parser(__doc__, 48293, save="outside")
    p.add_argument("--only", default=",".join(PARTS), help="the parts to run, with commas (default: all)")
    a = p.parse_args()
    ok = gamectl.Checks()
    with gamectl.HiddenGame(a.exe, a.iso, a.data, a.port, prefix="remote_check_", save="outside") as g:
        g.boot()
        g.load_save()
        g.send("setting display.frame_cap 60")
        for part in a.only.split(","):
            PARTS[part](Toy(g), ok)
    return 1 if ok.fails else 0


if __name__ == "__main__":
    sys.exit(main())
