#!/usr/bin/env python3
"""Pool in the Ganton bar and the trainer's RC vehicles, in hidden runs of the game.

    python3 tools/pool_rc_check.py --exe build/sa --iso DISC.iso --data DIR

Pool: the press that starts the match must not quit it (sa_startpress.cpp), the mouse must strike the cue ball while the script
holds the controls (sa_controls.cpp ScriptStick), and a new press still quits. RC vehicles (sa_trainer_rc.inc): CJ is not drawn
while he drives one, the get-out button puts him on foot and the game goes on. Exit 0: all passed.
"""
import os
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402

SCRIPT_SPACE, MISSION_LOCALS = 0x6B1FF0, 0x6F3AC0
ON_MISSION = 1636                 # main.scm's ONMISSION variable
STAGE, QUIT = 34, 108             # the pool mission's locals: 1 bet, 5 aim, 7 strike, 8 and up the balls roll; 1 = leave
BET, AIM, STRIKE = 1, 5, 7
DONT_DRAW = 0x4AC                 # CPed: bit 1 = not drawn
RC_MODELS = (441, 464, 465, 501, 564, 594)


def game_int(g, address):
    return struct.unpack("<i", bytes.fromhex(g.send("peek 0x%x 4" % address).split()[1]))[0]


def until(test, limit):
    end = time.time() + limit
    while time.time() < end:
        if test():
            return True
        time.sleep(0.1)
    return False


def pool(a, ok):
    with gamectl.HiddenGame(a.exe, a.iso, a.data, a.port, prefix="pool_check_", save="outside") as g:
        g.boot()
        g.load_save()
        g.send("setting display.frame_cap 60")
        on_mission = lambda: game_int(g, SCRIPT_SPACE + ON_MISSION) != 0
        stage = lambda: game_int(g, MISSION_LOCALS + 4 * STAGE)
        g.send("trainer tp 501.98 -69.15 998.9 11")
        time.sleep(8)
        g.send("trainer tp 508.5 -86.1 998.94 11")  # beside the player with the cue
        time.sleep(4)
        g.send("press F 300")
        time.sleep(3)
        ok(on_mission() and stage() == BET, "pool: the match stays open after the press that starts it")
        g.send("press Shift 200")
        ok(until(lambda: stage() == AIM, 15), "pool: bet accepted, aiming")
        time.sleep(1)
        g.send("press Shift 200")
        ok(until(lambda: stage() == STRIKE, 10), "pool: ready to strike")
        time.sleep(2)
        g.send("mouse rate 0 1000 500")
        time.sleep(0.6)
        g.send("mouse rate 0 -4000 300")
        ok(until(lambda: stage() > STRIKE, 8), "pool: the mouse strikes the cue ball")
        time.sleep(10)
        ok(on_mission() and game_int(g, MISSION_LOCALS + 4 * QUIT) == 0, "pool: the match goes on after the shot")
    with gamectl.HiddenGame(a.exe, a.iso, a.data, a.port, prefix="pool_check_", save="outside") as g:
        g.boot()
        g.load_save()
        g.send("setting display.frame_cap 60")
        g.send("trainer tp 501.98 -69.15 998.9 11")
        time.sleep(8)
        g.send("trainer tp 508.5 -86.1 998.94 11")
        time.sleep(4)
        g.send("press F 300")
        time.sleep(3)
        g.send("press F 300")
        ok(until(lambda: game_int(g, SCRIPT_SPACE + ON_MISSION) == 0, 8), "pool: a second press quits from the bet")


def rc(a, ok):
    for model in RC_MODELS:
        with gamectl.HiddenGame(a.exe, a.iso, a.data, a.port, prefix="rc_check_", save="outside") as g:
            g.boot()
            g.load_save()
            g.send("trainer veh %d drive" % model)
            time.sleep(3)
            ped = int(g.send("ctx").split()[2], 16)
            ok(game_int(g, ped + DONT_DRAW) & 2, "RC %d: CJ is not drawn while driving" % model)
            g.send("press F 300")
            ok(until(lambda: g.send("ctx").split()[1] == "foot", 5), "RC %d: the get-out button lets him out" % model)
            time.sleep(10)  # the freeze was reported after 8 s without a game frame
            with open(g.log_path, encoding="utf-8", errors="replace") as f:
                stopped = "game thread stopped" in f.read()
            ok(not stopped and not game_int(g, ped + DONT_DRAW) & 2, "RC %d: the game goes on and CJ is drawn again" % model)


def main():
    a = gamectl.hidden_parser(__doc__, 48291, save="outside").parse_args()
    ok = gamectl.Checks()
    pool(a, ok)
    rc(a, ok)
    return 1 if ok.fails else 0


if __name__ == "__main__":
    sys.exit(main())
