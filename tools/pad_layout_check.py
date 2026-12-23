#!/usr/bin/env python3
"""Hidden check of the Modern gamepad layout (controls.pad_layout, docs/CONTROLS.md "Gamepad layout"): a stand-in pad drives a car
and a motorbike with the right trigger, and the buttons on foot, on a bicycle and with the Classic layout stay as they were.

    python3 tools/pad_layout_check.py --exe build/sa --iso ISO --data DATA
"""
import math
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402

L2, R2, CROSS, SQUARE = 0x0100, 0x0200, 0x4000, 0x8000
SOUTH, WEST = 1, 4  # platform::GamepadButton bits


def main():
    g = gamectl.HiddenGame.from_cli(__doc__, 47993, "pad_layout_", save="outside", unset=("SA_PAD_LAYOUT", "SA_PROMPTS"))
    c = g.send
    check = gamectl.Checks("  ")

    def pad(buttons=0, left=0.0, right=0.0):
        """The place the game sees, and the four buttons it gets, with these held."""
        c("pad2 hold 0")
        c("pad2 trigger 0 0")
        time.sleep(0.4)
        c("pad2 hold %x" % buttons)
        c("pad2 trigger %s %s" % (left, right))
        time.sleep(0.4)
        r = c("pad").split()
        return r[1], ~int(r[2], 16) & (L2 | R2 | CROSS | SQUARE)

    def spot():
        return [float(v) for v in gamectl.reply_fields(c("trainer status"))["pos"].split(",")[:2]]

    def vehicle(model, context):
        c("trainer tp 2495 -1668 14")
        time.sleep(3)
        c("trainer veh %d drive" % model)
        check(gamectl.until(lambda: c("ctx").split()[1] == context, 20), "in a %s" % context)

    with g:
        g.boot(600.0)
        c("menu close")
        c("trainer close")
        c("pad2 on")
        c("setting controls.pad_roles 0")
        check(c("setting controls.pad_layout") == "ok 0", "Classic is the default")
        c("setting controls.pad_layout 1")
        check(pad(right=1.0) == ("foot", R2), "on foot the right trigger stays R2")
        vehicle(411, "car")
        got = pad(right=1.0)
        check(got == ("car", CROSS), "car: right trigger = gas (%s %x)" % got)
        start = spot()
        time.sleep(1.5)
        moved = math.dist(start, spot())
        check(moved > 5.0, "car: it drives off (%.1f m in 1.5 s)" % moved)
        check(pad(left=1.0)[1] == SQUARE, "car: left trigger = brake")
        check(pad(SOUTH | WEST)[1] == R2 | L2, "car: Cross and Square look right / left")
        text = "Press ~x~ ~q~ ~v~ ~m~ ~o~"
        check("(RT) (LT) (A) (X) (B)" in c("glyphs text xbox " + text), "car: Xbox prompts")
        check("~v~ ~m~ ~x~ ~q~ ~o~" in c("glyphs text playstation " + text), "car: PlayStation prompts")
        pad()
        c("setting controls.pad_layout 0")
        check(pad(right=1.0)[1] == R2 and pad(SOUTH)[1] == CROSS, "Classic in a car: as before")
        c("setting controls.pad_layout 1")
        pad()
        vehicle(522, "bike")
        # the ride comes last: full gas from here ends at a wall, and CJ on foot
        got = pad(left=1.0), pad(SOUTH)
        check(got == (("bike", SQUARE), ("bike", R2)), "motorbike: brake, look (%s)" % (got,))
        check("(RT)" in c("glyphs text xbox Press ~x~"), "motorbike: prompts")
        check(pad(right=1.0) == ("bike", CROSS), "motorbike: right trigger = gas")
        start = spot()
        time.sleep(1.5)
        moved = math.dist(start, spot())
        check(moved > 5.0, "motorbike: it drives off (%.1f m in 1.5 s)" % moved)
        time.sleep(1.5)
        print("  after the ride: " + c("ctx"))
        pad()
        vehicle(510, "bike")  # a mountain bike
        check(pad(right=1.0) == ("bike", R2) and pad(SOUTH)[1] == CROSS, "a bicycle keeps its buttons")
        check("(A)" in c("glyphs text xbox Press ~x~"), "bicycle: prompts as before")
        pad()
    sys.exit(1 if check.fails else 0)


if __name__ == "__main__":
    main()
