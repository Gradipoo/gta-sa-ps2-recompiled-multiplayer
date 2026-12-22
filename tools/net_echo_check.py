#!/usr/bin/env python3
"""Nobody's car multiplies: four hidden games in one session (docs/MULTIPLAYER.md, the shared streets).

    python3 tools/net_echo_check.py --exe build/sa --iso GAME.iso --data DATA_FOLDER

A game that takes a copy of somebody's car out of its streets must not report it as its own on the way: the others would make copies of the
copy. Four players made piles of cars that way, or lost the car they had just left. One player gets out of and into a car that traffic
never has; every game must hold exactly one of it. Exits non-zero when not.
"""
import argparse
import os
import struct
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402
from mission_start_check import guest_bytes  # noqa: E402

PLAYERS = 4
RARE_CAR = 411
HANDOVER = 0.25  # seconds in which the driven car and the parked one may both be there
HERE = (1450.0, -1732.0, 13.6)
VEHICLE_POOL, VEHICLE_SIZE, MODEL_WORD = 0x66B91C, 0xA80, 0x20  # kVehPoolPtr, kVehPoolStride, the word that ends with kEntModelIndex: src/game/sa_addr.h


def count_cars(game, model):
    pool = struct.unpack("<I", guest_bytes(game, VEHICLE_POOL, 4))[0]
    first, flags, size = struct.unpack("<3I", guest_bytes(game, pool, 12))
    used = [s for s, f in enumerate(guest_bytes(game, flags, size)) if not f & 0x80]
    return sum(struct.unpack("<I", guest_bytes(game, first + s * VEHICLE_SIZE + MODEL_WORD, 4))[0] >> 16 == model for s in used)


def secondsText(times):
    return " ".join("%.2f" % t for t in times)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in ("--exe", "--iso", "--data"):
        ap.add_argument(name, required=True)
    ap.add_argument("--port", type=int, default=47841)
    ap.add_argument("--rounds", type=int, default=6)
    a = ap.parse_args()
    games = [gamectl.HiddenGame(a.exe, a.iso, a.data, a.port + p, prefix="echo%d_" % p, save="outside") for p in range(PLAYERS)]

    try:
        boots = [threading.Thread(target=g.boot) for g in games]
        [t.start() for t in boots]
        [t.join() for t in boots]
        for g in games:
            g.send("trainer god 1")
            g.send("trainer neverwanted 1")
        games[0].send("net host 127.0.0.1:7794")
        for g in games[1:]:
            g.send("net join 127.0.0.1:7794")
        for p, g in enumerate(games):
            g.send("trainer tp %f %f %f" % (HERE[0] + 5.0 * p, HERE[1] + 2.0 * (p % 2), HERE[2]))
        time.sleep(12)
        games[1].send("trainer veh %d drive" % RARE_CAR)
        time.sleep(3)
        longest, since, least = [0.0] * PLAYERS, [0.0] * PLAYERS, [9] * PLAYERS
        for r in range(a.rounds):  # out of the car, and by the next round back into it
            games[1].send("press F 200")
            until = time.time() + 6
            while time.time() < until:
                for p, g in enumerate(games):
                    now, several = time.time(), count_cars(g, RARE_CAR) > 1
                    since[p] = (since[p] or now) if several else 0.0
                    longest[p] = max(longest[p], now - since[p] if several else 0.0)
            for p, g in enumerate(games):
                least[p] = min(least[p], count_cars(g, RARE_CAR))
            print("     %d: %s; longest with more than one, per game: %s s" % (r + 1, games[1].send("net").split(" me=")[1].split(",")[0], secondsText(longest)), flush=True)
    finally:
        for g in games:
            g.close()
    many, gone = max(longest) > HANDOVER, min(least) < 1
    print("%s one car stays one car in all %d games; longest with more: %s s" % ("FAIL" if many else "ok  ", PLAYERS, secondsText(longest)))
    print("%s and nobody loses it: %s" % ("FAIL" if gone else "ok  ", least))
    return 1 if many or gone else 0


if __name__ == "__main__":
    sys.exit(main())
