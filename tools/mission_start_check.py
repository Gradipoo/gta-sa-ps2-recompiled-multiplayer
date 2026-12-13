#!/usr/bin/env python3
"""Starts missions by number in hidden games and looks for stops: each mission gets a new game from the test save, its opening scene
is skipped with Cross after a moment, then it runs on. Reported: a game that ended, a guest fault, a game thread that stopped.
python3 tools/mission_start_check.py --exe build/sa --iso ISO --data EMPTY_DIR [--missions 73,66 | 11-134] [--jobs 3] [--secs 60]
The number is the mission's place in main.scm's list (11 Big Smoke, 12 Ryder, 73 Supply Lines). The save has none of the story
behind it, so a mission may behave oddly or fail at once: only a stop counts. `--watch` lets the scene play to its end unskipped.
The default is the missions that clear their cutscene twice (73 Supply Lines, 66 Mike Toreno): they stopped until 0.1.2 (issue #33).

Missions 36 (a lowrider, its handle in $8788) and 132 (a mountain bike, the course 1 to 3 in $7196) need what their launcher
script sets first. Started on foot they stop the game on a vehicle that does not exist: the test's fault, not the game's.
"""
import os
import re
import struct
import sys
import time
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402

SCRIPT_SPACE, ACTIVE_SCRIPTS, ON_MISSION = 0x6B1FF0, 0x66B508, 1636
MAIN_SCRIPT_END = 190000
STOP = re.compile(r"guest-branch:missing-target|guest fault|game thread stopped|no function for|Segmentation|unhandled", re.I)


def guest_bytes(g, address, size):
    return bytes.fromhex(g.send("peek 0x%x %d" % (address, size)).split()[1])


def scripts(g):
    """the running scripts: name -> (address, base, place, is a mission, stack depth)"""
    out, p = {}, struct.unpack("<I", guest_bytes(g, ACTIVE_SCRIPTS, 4))[0]
    while p and len(out) < 96:
        h = guest_bytes(g, p, 0xE0)
        base, place = struct.unpack_from("<II", h, 0x10)
        out[h[8:16].split(b"\0")[0].decode("latin1")] = (p, base, place, bool(h[0xDC]), struct.unpack_from("<H", h, 0x38)[0])
        p = struct.unpack_from("<I", h, 0)[0]
    return out


def start_mission(g, number):
    """"start mission N, wait" written over a waiting main script for a moment; then its own code and place come back"""
    v = next(v for v in scripts(g).values() if not v[3] and v[4] == 0 and 0 < v[2] - SCRIPT_SPACE < MAIN_SCRIPT_END)
    code = struct.pack("<HBhHBh", 0x0417, 5, number, 0x0001, 5, 30000)
    old, after = guest_bytes(g, v[2], len(code)), struct.pack("<I", v[2] + len(code))
    g.send("poke 0x%x %s" % (v[2], code.hex()))
    end = time.time() + 20
    while time.time() < end and guest_bytes(g, v[0] + 0x14, 4) != after:
        time.sleep(0.05)
    started = guest_bytes(g, v[0] + 0x14, 4) == after
    g.send("poke 0x%x %s" % (v[2], old.hex()))
    g.send("poke 0x%x %s" % (v[0] + 0x14, struct.pack("<I", v[2]).hex()))
    return started


def one(a, number, port):
    state = why = ""
    with gamectl.HiddenGame(a.exe, a.iso, a.data, port, prefix="mission_%d_" % number, save="outside") as g:
        try:
            g.boot()
            g.load_save()
            g.send("trainer god 1")
            if not start_mission(g, number):
                return number, "", "could not start it"
            begin, places = time.time(), []
            while time.time() - begin < a.secs:
                if g.proc.poll() is not None:
                    why = "the game ended, code %s" % g.proc.poll()
                    break
                now = [(n, v[2] - v[1]) for n, v in scripts(g).items() if v[3]]
                places += [p for p in now if p not in places]
                if not a.watch and 5 < time.time() - begin < a.secs * 0.6:
                    g.send("press Shift 150")
                time.sleep(1.5)
                if not now:
                    places.append(("ended", 0))
                    break
            state = "%s at %d (%d places seen)" % (places[-1] + (len(places),)) if places else "never ran"
            if a.shots and not why:
                g.send("screenshot " + os.path.join(os.path.abspath(a.shots), "mission_%03d.png" % number))
                time.sleep(1)
        except (OSError, TimeoutError, StopIteration, SystemExit) as e:
            why = why or "no answer: %r, exit code %s" % (e, g.proc.poll())
        with open(g.log_path, errors="replace") as f:
            hits = [line.strip() for line in f if STOP.search(line)]
        if hits:
            why = (why + " " + hits[0][:170]).strip()
    return number, state, why


def main():
    p = gamectl.hidden_parser(__doc__.split("\n")[0], 48400)
    p.add_argument("--missions", default="73,66")
    p.add_argument("--jobs", type=int, default=2)
    p.add_argument("--secs", type=float, default=60)
    p.add_argument("--watch", action="store_true")
    p.add_argument("--shots", help="folder for a picture of each mission")
    a = p.parse_args()
    numbers = []
    for part in a.missions.split(","):
        lo, _, hi = part.partition("-")
        numbers += range(int(lo), int(hi or lo) + 1)
    if a.shots:
        os.makedirs(a.shots, exist_ok=True)
    bad = 0
    with ThreadPoolExecutor(min(a.jobs, 8)) as pool:
        for number, state, why in pool.map(lambda kn: one(a, kn[1], a.port + 2 * kn[0]), enumerate(numbers)):
            bad += bool(why)
            print("%s mission %3d: %s%s" % ("FAIL" if why else "ok  ", number, state, "  " + why if why else ""), flush=True)
    print("mission starts: %d of %d without a stop" % (len(numbers) - bad, len(numbers)))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
