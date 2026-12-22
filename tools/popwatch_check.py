#!/usr/bin/env python3
"""Hidden check of where traffic and pedestrians spawn and despawn (src/game/sa_popspawn.cpp, `popwatch` command).

    python3 tools/popwatch_check.py --exe build/sa --iso build/iso/sa_usa_v103.iso --data <dir with cache/ mc0/ mc1/> \
        --density 300 --policy off --scenario drive --seconds 180 --out result.json

Starts the game hidden (PS2X_HIDDEN, own control port, never a window), skips the intro, teleports to a busy part of Los
Santos, drives a car along a loop (cruise) or walks, and reads the watcher's counters: spawns and despawns of vehicles and
peds, how many happened inside the camera's view within 30 / 60 / 100 / 150 / 250 units (narrow = the game's frustum,
wide = widened by the policy's margin), how many generated vehicles overlapped another vehicle, and what the policy
rejected / deferred. --policy off = the game's own tests (SA_REALISTIC_SPAWN=0), on = realistic spawning.
Also in the result: head (heading snaps of traffic cars and frames they travelled against their forward axis: the path-curve
time fix, SA_CAR_CURVE_TIME) and los (the line-of-sight test behind "out of sight": calls, blocked, its self-check).

--save outside starts from that test save instead of a new game (whose first mission keeps the streets empty). --streets: the drive
follows the streets through the same places (the game's own road network, one loop about 2.5 km: --speed 15 ends it in 180 s)
instead of straight lines between them. Printed at the end: cars that appeared and went per 30 s of the run, cars alive over time,
what became of the game's removals of cars, how much of the route was driven, with --log the cars that travelled backwards. Exit 3 and INCOMPLETE: fewer than --min-cars cars
appeared (default 100: such a run says nothing about traffic), or the route was not driven to its end.

The numbers are from the game's memory (pools + camera matrix), not from the picture. "in view" means inside the frustum;
gen_sight splits generator spawns into in the picture and in sight / in the picture behind the map (line of sight blocked) /
in front outside the picture / behind the camera.
"""
import argparse
import json
import math
import os
import re
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import gamectl  # noqa: E402

# a loop through Ganton / Idlewood / Jefferson (public map coordinates; the car follows it kinematically at constant speed)
ROUTE = [(2495, -1688, 14.5), (2229, -1721, 14.0), (2105, -1806, 14.0), (1970, -1740, 13.5), (1960, -1480, 13.5),
         (2240, -1470, 14.0), (2500, -1470, 14.5), (2495, -1688, 14.5)]
# --streets begins and ends in the road: at CJ's door (2495 -1688) the first mission starts, and it empties the streets
STREETS = [(2495, -1667, 13.8)] + ROUTE[1:-1] + [(2495, -1667, 13.8)]
START = {"drive": (2495.0, -1688.0, 14.5), "walk": (2105.3, -1806.5, 14.0)}


def parse(line):
    """`ok policy=on frames=N ... veh{k=v ...} ped{...} ...` -> nested dict (slash lists become int lists)."""
    out = {}
    line = re.sub(r" lastclose\{[^}]*\}", "", line)  # (braces inside veh{})
    for name, body in re.findall(r"(veh|ped|head|los)\{([^}]*)\}", line):
        d = {}
        for k, v in re.findall(r"([a-z_]+)=([0-9./]+)", body):
            d[k] = [int(x) for x in v.split("/")] if "/" in v else (float(v) if "." in v else int(v))
        out[name] = d
    m = re.search(r"frames=(\d+)", line)
    out["frames"] = int(m.group(1)) if m else 0
    for k in ("check_car", "check_ped", "carsite"):
        m = re.search(k + r"[^=]*=([0-9/]+)", line)
        if m:
            out[k] = [int(x) for x in m.group(1).split("/")]
    return out


def street_mod(folder):
    """A small script mod: `lua exec` asks it for map.route (docs/MODS.md), and it keeps the car whole: three minutes of bumping into
    traffic set it on fire."""
    mod = os.path.join(folder, "streetroute")
    os.makedirs(os.path.join(mod, "scripts"))
    with open(os.path.join(mod, "mod.ini"), "w") as f:
        f.write("name=streetroute\nauthor=test\nversion=1\ndescription=asks for a way along the streets\n")
    with open(os.path.join(mod, "scripts", "main.lua"), "w") as f:
        f.write("WAY = {}\ntimer.every(1000, function() local c = player.vehicle() if c then vehicle.setHealth(c, 1000) end end)\n")


def street_route(cmd):
    """ROUTE along the streets: the points of one loop, closed."""
    def lua(code):
        r = cmd("lua exec streetroute " + code, 60.0)
        if not r.startswith("ok"):
            sys.exit("popwatch_check: lua exec: " + r)
        return r[3:]
    out = []
    for a, b in zip(STREETS, STREETS[1:]):
        n = int(float(lua("local why WAY, why = map.route(%g, %g, nil, %g, %g) return WAY and #WAY or why" % (a[0], a[1], b[0], b[1]))))
        for i in range(1, n + 1, 8):
            got = lua("local s = '' for i = %d, %d do local p = WAY[i] s = s .. string.format('%%.1f,%%.1f,%%.1f;', p.x, p.y, p.z) end return s" % (i, min(n, i + 7)))
            out += [tuple(float(v) for v in p.split(",")) for p in got.strip().strip(";").split(";")]
    return [(x, y, z + 0.8) for x, y, z in out]


def backwards(path):
    """SA_POPWATCH_LOG after the last `popwatch reset`: per car (slot, model, born) the frames it travelled against its forward axis, the
    stretches, its distance from the player, and in how many only the 5 s memory (not the old 150 frames) held its removal back."""
    cars, last = {}, 0
    with open(path, errors="replace") as f:
        for line in f:
            m = re.match(r"(\d+) (V\w+|P\w+) ", line)
            if not m or m.group(2) == "VPRE":  # (VPRE: older frames)
                continue
            if int(m.group(1)) < last - 100:
                cars = {}
            last = int(m.group(1))
            if m.group(2) not in ("VBACK", "VBACKEND"):
                continue
            v = dict(re.findall(r"(\w+)=(\S+)", line))
            c = cars.setdefault((v["slot"], v["model"], v["born"]), {"slot": int(v["slot"]), "model": int(v["model"]), "frames": 0, "stretches": 0, "longest": 0,
                                                                    "held": 0, "near": 1e9, "far": 0.0, "ends": {}})
            c["near"], c["far"] = min(c["near"], float(v["pd"])), max(c["far"], float(v["pd"]))
            if m.group(2) == "VBACKEND":
                n = int(v["frames"])
                c["frames"], c["stretches"], c["longest"], c["held"] = c["frames"] + n, c["stretches"] + 1, max(c["longest"], n), c["held"] + int(v["held"])
                c["ends"][v["end"]] = c["ends"].get(v["end"], 0) + 1
    return sorted(cars.values(), key=lambda c: -c["frames"])


def traffic_report(rows, way, min_cars):
    """rows: (seconds, parsed popwatch, player's place, cars in the pool). Prints the cars' part; the reasons why the run is no proof."""
    last, bins = rows[-1][1]["veh"], []
    for k in range(int(rows[-1][0] // 30 + 0.5)):
        upto = [r for r in rows if r[0] <= 30 * (k + 1) + 2]
        before = [r for r in rows if r[0] <= 30 * k + 2] if k else []
        of = lambda key: upto[-1][1]["veh"][key] - (before[-1][1]["veh"][key] if before else 0)  # noqa: E731
        alive = [r[3] for r in upto[len(before):]] or [0]
        bins.append({"from_s": 30 * k, "appeared": of("spawn"), "went": of("despawn"), "alive_mean": round(sum(alive) / len(alive), 1),
                     "alive_min": min(alive), "alive_max": max(alive)})
    for b in bins:
        print("cars %(from_s)3d s +30: appeared %(appeared)3d, went %(went)3d, in the world %(alive_mean)s (%(alive_min)d to %(alive_max)d)" % b)
    # the hook before PossiblyRemoveVehicle puts a removal off (deferred) or lets the game judge the car (its GetIsOnScreen call: check_car)
    judged = sum(rows[-1][1].get("check_car", [0]))
    cars = {"put_off": last["deferred"], "judged_by_the_game": judged, "removed": last["game_rm"], "per_30s": bins}
    print("removals of cars asked %d: put off %d, judged by the game %d, removed %d" % (judged + last["deferred"], last["deferred"], judged, last["game_rm"]))
    why = []
    if last["spawn"] < min_cars:
        why.append("only %d cars appeared (--min-cars %d)" % (last["spawn"], min_cars))
    if way:
        places = [r[2] for r in rows if r[2]]
        missed = [p for p in way if min((math.dist(p[:2], q[:2]) for q in places), default=1e9) > 30.0]
        length = sum(math.dist(a[:2], b[:2]) for a, b in zip(way, way[1:]))
        cars["route"] = {"length": round(length), "points": len(way), "missed": len(missed),
                         "driven": round(sum(math.dist(a[:2], b[:2]) for a, b in zip(places, places[1:])))}
        print("route: %(length)d m a loop, %(driven)d m driven, %(missed)d of %(points)d points not reached" % cars["route"])
        if missed:
            why.append("the route was not driven to its end (%d of %d points not reached)" % (len(missed), len(way)))
    return cars, why


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    gamectl.add_hidden_args(ap, 47931, keep=False, data_help="a data dir with cache/ mc0/ mc1/ (copied: the original stays untouched)")
    ap.add_argument("--density", type=int, default=300, help="traffic and ped density percent (default 300)")
    ap.add_argument("--spawn-dist", type=int, default=200)
    ap.add_argument("--view-dist", type=int, default=300)
    ap.add_argument("--lod-dist", type=int, default=300)
    ap.add_argument("--policy", choices=("on", "off"), default="on")
    ap.add_argument("--scenario", choices=("drive", "walk"), default="drive")
    ap.add_argument("--seconds", type=float, default=180.0, help="measured time, wall clock")
    ap.add_argument("--warmup", type=float, default=25.0)
    ap.add_argument("--speed", type=float, default=13.0, help="drive speed, m/s")
    ap.add_argument("--streets", action="store_true", help="the drive follows the streets (needs the mod scripts, SA_LUA)")
    ap.add_argument("--min-cars", type=int, default=100, help="fewer cars appeared: INCOMPLETE, exit 3 (default 100)")
    ap.add_argument("--spin", action="store_true", help="also turn the camera all the time (mouse injection), like a player looking around")
    ap.add_argument("--cap", type=int, help="frame cap (timing cap N: 30 / 60 / 120 / 0): game logic runs at it")
    ap.add_argument("--step", type=float, help="every frame exactly STEP ms of game time, unpaced (timing step); --warmup and --seconds are game time then: 33.3 = 30 fps, 16.7 = 60, 8.3 = 120 - independent of how fast the machine is")
    ap.add_argument("--out", help="write the result as JSON")
    ap.add_argument("--log", help="write every spawn / despawn event here (SA_POPWATCH_LOG)")
    ap.add_argument("--keep", action="store_true", help="leave the game running at the end")
    a = ap.parse_args()

    env = {"PS2X_CAPTURE_SIZE": "960x672", "SA_CAR_DENSITY": str(a.density), "SA_PED_DENSITY": str(a.density),
           "SA_SPAWN_DIST": str(a.spawn_dist), "SA_VIEW_DIST": str(a.view_dist), "SA_LOD_DIST": str(a.lod_dist),
           "SA_REALISTIC_SPAWN": "1" if a.policy == "on" else "0"}
    if a.log:
        env["SA_POPWATCH_LOG"] = os.path.abspath(a.log)
    g = gamectl.HiddenGame(a.exe, a.iso, a.data, a.port, env=env, prefix="popwatch_", skip=("mods*", "recordings"), start=False, save=a.save)
    if a.streets:
        street_mod(os.path.join(g.data, "mods"))
    route = os.path.join(g.work, "route.txt")
    with open(route, "w") as f:
        for p in ROUTE:
            f.write("%g %g %g\n" % p)
    g.start()
    cmd = g.send

    try:
        g.boot(1500.0)  # a hidden run can queue for a game slot behind other agents (tools/slots.py)
        cmd("trainer god 1")
        cmd("trainer time 12 0 freeze")
        cmd("trainer weather 1")
        x, y, z = STREETS[0] if a.streets else START[a.scenario]
        cmd("trainer tp %g %g %g" % (x, y, z))
        time.sleep(8)
        way = []
        if a.scenario == "drive":
            if a.streets:
                cmd("trainer neverwanted 1")
                way = street_route(cmd)
                with open(route, "w") as f:
                    f.writelines("%g %g %g\n" % p for p in way)
            for attempt in range(4):  # the trainer job can take a while on a loaded machine
                try:
                    cmd("trainer veh 411 drive", 60.0)
                    break
                except OSError:
                    time.sleep(5)
            time.sleep(4)
            cmd("popwatch drive %s %g" % (route, a.speed))
        else:
            cmd("key W down")
        if a.step:
            cmd("timing cap 60")
            cmd("timing step %g" % a.step)
        if a.cap is not None:
            cmd("timing cap %d" % a.cap)
        def game_seconds():
            return float(re.search(r"gametime_s=([0-9.]+)", cmd("popwatch")).group(1))
        if a.step:  # unpaced: wall time says nothing, --warmup and --seconds count game time
            cmd("popwatch reset")
            while game_seconds() < a.warmup:
                time.sleep(0.25)
        else:
            time.sleep(a.warmup)
        if a.streets:  # the game's own factor, before the setting: a mission that wants empty streets sets it to 0
            own = re.search(r" car=[0-9.]+x([0-9.]+)", cmd("density"))
            if not own or float(own.group(1)) <= 0.0:
                sys.exit("popwatch_check: the game's own traffic factor is 0 (a mission runs?): no traffic to measure")
        cmd("popwatch reset")
        t0, now = time.time(), 0.0
        samples, rows, shown = [], [], 0
        while now < a.seconds:
            if a.spin:
                for _ in range(5):
                    cmd("mouse 60 0 120")
                    time.sleep(2.5)
            else:
                time.sleep(0.25 if a.step else min(2.0, max(0.5, a.seconds - now)))
            line = cmd("popwatch")
            samples.append(line)
            at, cars = re.search(r" plr=(-?\d+),(-?\d+)", line), re.search(r" peds=(\d+)/.* vehs=(\d+)/", cmd("density"))
            now = float(re.search(r"gametime_s=([0-9.]+)", line).group(1)) if a.step else time.time() - t0
            rows.append((now, parse(line), tuple(map(int, at.groups())) if at else None, int(cars.group(2)) if cars else 0, int(cars.group(1)) if cars else 0))
            if a.spin or now - shown >= 15.0:
                shown = now
                print("[%4.0fs] %s" % (now, line[:200]), flush=True)
        final = samples[-1]
        gt = re.search(r"gametime_s=([0-9.]+)", final)
        res = {"gametime_s": float(gt.group(1)) if gt else 0.0, "args": vars(a), "popwatch": parse(final), "density": cmd("density"), "cam": cmd("popwatch cam"), "perf": cmd("perf")[:120]}
        print(json.dumps(res["popwatch"], indent=1))
        res["cars"], incomplete = traffic_report(rows, way, a.min_cars)
        res["cars"]["alive"] = [(round(r[0], 1), r[3], r[4]) for r in rows]  # seconds, cars, peds
        res["incomplete"] = incomplete
        print("in the world, mean: cars %.1f, peds %.1f; %.0f frames a second of game time" % (sum(r[3] for r in rows) / len(rows), sum(r[4] for r in rows) / len(rows),
              rows[-1][1].get("frames", 0) / max(0.1, res["gametime_s"])))
        if a.log:
            res["cars"]["backwards"] = back = backwards(a.log)
            print("cars that travelled backwards: %d, %d frames in all, %d of them held back only by the 5 s memory" % (len(back), sum(c["frames"] for c in back), sum(c["held"] for c in back)))
            for c in back[:8]:
                print("  slot %(slot)d model %(model)d: %(frames)d frames in %(stretches)d stretches (longest %(longest)d), held %(held)d, %(near).0f to %(far).0f m from the player, ended %(ends)s" % c)
        if a.out:
            with open(a.out, "w") as f:
                json.dump(res, f, indent=1)
    finally:
        if not a.keep:
            g.close()
    if incomplete:
        print("INCOMPLETE: " + "; ".join(incomplete))
        sys.exit(3)


if __name__ == "__main__":
    main()
