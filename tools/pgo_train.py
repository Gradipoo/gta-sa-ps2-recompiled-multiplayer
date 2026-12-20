#!/usr/bin/env python3
"""Trains the profile the game is optimised with (docs/PERFORMANCE.md "Profile-guided optimisation").

    python3 tools/build.py --opt pgo --train ISO      the whole thing: instrumented build, this tour, build/pgo/sa.profdata
    python3 tools/pgo_train.py --exe build/pgo-gen/sa --iso SA.iso --data EMPTY_DIR --out FILE.profraw [--short]

One hidden, silent game from the test save made outside, at the game's own crowds: busy streets of the three cities and the country,
standing, on foot, in a car, on a motorbike and in the air, rain and night, a shooting with the police, shops and clubs, the pause
menu and the beginning of two missions. About 12 minutes (--short: 4). The instrumented game writes FILE.profraw when it quits.
"""
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402
from interior_check import DOORS, ask  # noqa: E402

STREETS = (("LS Idlewood", (1960, -1755, 14)), ("SF Doherty", (-2000, 150, 28.5)), ("LV Strip", (2050, 1300, 11.5)),
           ("LS downtown", (1480, -1660, 14)), ("LS Grove Street", (2495, -1667, 13.4)), ("SF north", (-2650, 1410, 7.1)),
           ("country", (200, -150, 1.6)), ("desert", (-180, 1100, 19.7)))
CAR, BIKE, HELICOPTER, BOAT = 445, 522, 487, 452
ROOMS = ("casino", "caligula", "jizzy", "shop", "bar")
MISSIONS = (12, 20)
KEYS = ("W", "A", "D", "S", "Space", "MouseLeft", "MouseRight")


class Tour:
    def __init__(self, game, short=False):
        self.g, self.short = game, short

    def ask(self, *commands):
        for c in commands:
            ask(self.g, c, 120.0)

    def stay(self, secs):
        time.sleep(secs / 3.0 if self.short else secs)
        if self.g.proc.poll() is not None:
            raise RuntimeError("the game ended, code %s" % self.g.proc.poll())

    def hold(self, secs, *keys):
        self.ask(*["key %s down" % k for k in keys])
        self.stay(secs)
        self.ask(*["key %s up" % k for k in keys])

    def note(self, what):
        m = re.search(r"game_fps=[\d.]+", ask(self.g, "perf"))
        print("[train] %-28s %s" % (what, m.group(0) if m else "no answer"), flush=True)

    def drive(self, model, secs):
        self.ask("trainer veh %d drive" % model)
        self.stay(3)
        for turn in ("A", "D"):
            self.hold(secs * 0.4, "W")
            self.hold(secs * 0.1, "W", turn)
        self.ask("trainer eject")

    def streets(self):
        for name, at in STREETS[:3] if self.short else STREETS:
            self.ask("trainer tp %g %g %g 0" % at)
            self.stay(14)
            self.hold(10, "W")
            self.ask("mouse 900 0 20")
            self.hold(5, "W", "Space")
            self.drive(CAR, 24)
            self.drive(BIKE, 14)
            self.note(name)

    def weather(self):
        self.ask("trainer time 22 0", "trainer weather 8", "trainer tp -2000 150 28.5 0")
        self.stay(12)
        self.drive(CAR, 16)
        self.ask("trainer time 12 0", "trainer weather 1")
        self.note("night and rain")

    def shooting(self):
        self.ask("trainer tp 1960 -1755 14 0", "trainer weapon 31 500", "trainer weapon 35 30", "trainer weapon 24 200")
        self.stay(8)
        self.ask("trainer wanted 4")
        for weapon in (31, 24, 35):
            self.ask("trainer weapon %d 100" % weapon)
            self.stay(2)
            for _ in range(3):
                self.ask("key MouseRight down", "mouse 500 0 8")
                self.hold(3, "MouseLeft")
                self.ask("key MouseRight up")
                self.hold(3, "W")
        self.note("shooting, the police")
        self.drive(CAR, 20)
        self.ask("trainer wanted 0")
        self.note("chased by the police")

    def rooms(self):
        for name in ROOMS[:2] if self.short else ROOMS:
            _, _, _, _, (x, y), area = DOORS[name]
            z = {"casino": 996.9, "caligula": 1012.4, "jizzy": 1443.7, "shop": 1003.5, "bar": 1000.7}[name]
            self.ask("trainer tp %g %g %g %d" % (x, y, z, area))
            self.stay(8)
            self.hold(5, "W")
            self.note("interior: " + name)
        self.ask("trainer tp 1480 -1660 14 0")
        self.stay(6)

    def air_and_sea(self):
        self.ask("trainer tp 1480 -1660 60 0", "trainer veh %d drive" % HELICOPTER)
        self.hold(20, "W")
        self.ask("trainer eject", "trainer tp -2650 1600 1 0", "trainer veh %d drive" % BOAT)
        self.hold(14, "W")
        self.ask("trainer eject")
        self.note("helicopter and boat")

    def menus(self):
        self.ask("trainer tp 1480 -1660 14 0")
        self.stay(5)
        self.ask("press Enter 150")
        self.stay(5)
        self.ask("press Enter 150")
        self.note("pause menu")

    def missions(self):
        from mission_start_check import end_mission, start_mission
        for number in MISSIONS[:1] if self.short else MISSIONS:
            ok = start_mission(self.g, number)
            for _ in range(10):
                self.stay(3)
                self.ask("press Shift 150")
            self.hold(8, "W")
            self.note("mission %d%s" % (number, "" if ok else " (did not start)"))
            if not self.short:
                end_mission(self.g)  # two at once overwrite each other
                self.ask("trainer god on")

    def run(self):
        self.ask("trainer god on")
        for part in (self.streets, self.weather, self.shooting, self.rooms, self.air_and_sea, self.menus, self.missions):
            try:
                part()
            except OSError as e:  # no answer in time: what ran so far counts, the next part gets its chance
                print("[train] %s: %r" % (part.__name__, e), flush=True)


def main():
    p = gamectl.hidden_parser(__doc__, 48660, save="outside")
    p.add_argument("--out", required=True, help="the .profraw to write")
    p.add_argument("--short", action="store_true")
    a = p.parse_args()
    out = os.path.abspath(a.out)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    # quit, then up to 3 minutes: the game writes its counters while it ends
    g = gamectl.HiddenGame(a.exe, a.iso, a.data, a.port, prefix="pgo_train_", save=a.save, env={"LLVM_PROFILE_FILE": out},
                           ini_lines=["display.frame_cap=120"], stop="wait", grace=180.0, quit_timeout=60.0)
    try:
        g.boot()
        Tour(g, a.short).run()
    except (OSError, RuntimeError, StopIteration) as e:
        print("[train] stopped early: %r" % e, flush=True)
    finally:
        g.close()
    if not os.path.isfile(out):
        sys.exit("the game wrote no profile: " + out)
    print("[train] %s: %.1f MB" % (out, os.path.getsize(out) / 1e6))


if __name__ == "__main__":
    main()
