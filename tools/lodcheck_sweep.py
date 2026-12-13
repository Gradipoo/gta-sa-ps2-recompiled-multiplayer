#!/usr/bin/env python3
"""Floating-house sweep: the `lodcheck` control command (src/game/sa_lodcheck.cpp) over a list of places, two camera heights,
four headings, standing still and right after fast movement, in ONE hidden game.

    python3 tools/lodcheck_sweep.py --exe build/sa --iso build/iso/sa_usa_v103.iso --data <a data dir> --out DIR \\
        [--env SA_LOD_DIST=300 SA_VIEW_DIST=300] [--places 0,1,2] [--shots 12] [--port 49410]

Per place: `trainer tp` (noclip off; the game streams the scene and holds until the ground is there), settle, then the free
camera (`trainer freecam 1`) at about +3 and +80 units over the ground, turned to four headings, `lodcheck` at each (counts:
drawn houses, houses with no ground in the map, houses whose ground is neither drawn near nor through its far version, and
why). "Moved" rows: from the high pose the camera flies `--fly` units forward at the free camera's fast speed and `lodcheck`
runs at once and a few seconds later (the streamer is behind the camera then). Pictures (`--shots N`): the N worst checks,
taken at the same pose, named after the place. Output: out/results.jsonl (one JSON object per check), out/summary.txt, game.log.
Weather and the clock are locked. Exit 0 when the sweep ran."""
import json
import math
import os
import re
import sys
import time

from gamectl import hidden_parser, HiddenGame  # noqa: E402 (the tools folder is sys.path[0] when run as a script)

# the trainer's own place table (name | x y z): hills, edges and small towns; Grove Street is the flat reference
PLACE_TABLE = """Madd Dogg mansion | 1259 -785.5 92.5
Vinewood Hills | 1442.4 -880 54
Mulholland Intersection | 1000 -935 42.5
Verdant Bluffs | 1140 -1550 13.5
Palomino Creek | 2295 52 27
Montgomery | 1250 300 20
Blueberry | 250 -165 3.5
Angel Pine | -2085 -2430 31
Hashbury SF | -2490 -110 27
Paradiso SF | -2650 800 50
Juniper Hill SF | -2400 1000 48
Redsands West LV | 1050 2060 11
Prickle Pine LV | 1280 2530 11
Grove Street (flat) | 2495 -1688.5 14.5"""
PLACES = [(n.strip(), *map(float, c.split())) for n, c in (ln.split("|") for ln in PLACE_TABLE.splitlines())]
HEADINGS = [0.0, 1.5708, 3.1416, -1.5708]  # yaw: 0 = north, counter-clockwise (the trainer's)


def slug(s):
    return re.sub(r"[^a-z0-9]+", "_", s.lower()).strip("_")


class Rig:
    def __init__(self, g, out, max_shots, log):
        self.g, self.out, self.max_shots, self.log = g, out, max_shots, log
        self.rows, self.shots_left = [], max_shots
        self.cfg = "?"

    def cmd(self, c, timeout=60.0):
        try:
            return self.g.send(c, timeout)
        except OSError as e:
            return "EXC %s" % e

    def fcpos(self):
        m = re.search(r"pos=([-0-9.]+),([-0-9.]+),([-0-9.]+) yaw=([-0-9.]+) pitch=([-0-9.]+)", self.cmd("trainer fcpos"))
        return tuple(float(v) for v in m.groups()) if m else None

    def set_cfg(self, cfg):
        self.cfg = cfg[0]
        self.cmd("setting graphics.lod_distance " + cfg[1])
        self.cmd("setting graphics.view_distance " + cfg[2])

    def stop(self):
        self.cmd("trainer fcin 0 0 0 0 0 0")

    def steer(self, field, target, tol, slot, sign, loops, speed, wrap=False, fast=0):
        """Moves one free-camera value (an index into fcpos: 2 z, 3 yaw, 4 pitch) to `target` by held inputs (`trainer fcin`, input
        number `slot` of 0-5: forward, side, vertical, yaw, pitch, fast); `sign` -1 when a positive input lowers the value; `speed`:
        the value change per second of input, the time of each push is the distance / speed (at most 0.4 s)."""
        for _ in range(loops):
            p = self.fcpos()
            if not p:
                break
            d = target - p[field]
            if wrap:
                d = (d + math.pi) % (2 * math.pi) - math.pi
            if abs(d) < tol:
                break
            inputs = [0] * 6
            inputs[slot], inputs[5] = (1 if d * sign > 0 else -1), fast
            self.cmd("trainer fcin " + " ".join(str(v) for v in inputs))
            time.sleep(min(0.4, abs(d) / speed + 0.04))
            self.stop()

    def goto_z(self, z):
        self.steer(2, z, 2.0, 2, 1, 60, 60.0, fast=1)

    def turn_to(self, yaw):
        self.steer(3, yaw, 0.12, 3, -1, 60, 1.8, wrap=True)  # a positive yaw input lowers the yaw

    def pitch_to(self, pitch):
        self.steer(4, pitch, 0.05, 4, 1, 30, 1.4)

    def check(self, place, when, height, heading, extra=""):
        r = self.cmd("lodcheck R=350 cone=0.5 top=6", 60.0)
        row = {"cfg": self.cfg, "place": place, "when": when, "height": height, "heading": round(heading, 2), "raw": r}
        for k, v in re.findall(r"(\w+)=(-?[0-9.]+)", r.split(" ;; ")[0]):
            row[k] = float(v)
        row["worst"] = r.split(" ;; ")[1:]
        row["cam"] = self.fcpos()
        self.rows.append(row)
        with open(os.path.join(self.out, "results.jsonl"), "a") as fh:
            fh.write(json.dumps(row) + "\n")
        g = lambda k: int(row.get(k, 0))
        none = g("near_on_none") + g("far_on_none")
        self.log("  %-7s %-8s %-6s h=%+.1f houses=%d | near on: ground-near %d LOD-ground %d NONE %d nosup %d | far on: ground-near %d LOD-ground %d NONE %d nosup %d | lists %s %s" % (
            self.cfg, when, height, heading, g("houses"), g("near_on_near"), g("near_on_lod"), g("near_on_none"), g("near_nosupport"), g("far_on_near"), g("far_on_lod"),
            g("far_on_none"), g("far_nosupport"), re.search(r"lists=(\S+)", r).group(1) if "lists=" in r else "?", extra))
        for d in row["worst"][:3]:
            self.log("      " + d)
        return row

    def shot(self, place, row, tag):
        if self.shots_left <= 0 or int(row.get("near_on_none", 0)) + int(row.get("far_on_none", 0)) + int(row.get("near_on_lod", 0)) < 1:
            return
        self.shots_left -= 1
        path = os.path.join(self.out, "%s_%s_%s_%s.png" % (slug(place), tag, row["height"], row["heading"]))
        self.cmd("screenshot " + path, 30.0)


def main():
    ap = hidden_parser(__doc__, 49410)
    ap.add_argument("--out", required=True)
    options = {  # flag: (type, default, help)
        "--env": (str, [], "K=V for the game (SA_LOD_DIST, SA_VIEW_DIST, ...)"),
        "--places": (str, "", "comma separated indices into the place list (default: all)"),
        "--high": (float, 80.0, "the high camera, units over the ground"),
        "--fly": (float, 500.0, "units flown in the moved rows"),
        "--moved": (str, "0,4,8,11", "place indices that also get a moved row"),
        "--shots": (int, 12, "pictures of the checks with a house on a far-version ground"),
        "--cfgs": (str, "default:125:125,ps2:100:100,high:300:300", "NAME:detail%%:view%%, set live with `setting`"),
        "--moved-cfgs": (str, "default,high", "configs that also get the moved rows"),
        "--headings": (int, 2, "how many of the four headings"),
        "--cfg-wait": (float, 6.0, "seconds after a setting change"),
        "--settle": (float, 14.0, "seconds after a teleport before the checks"),
    }
    for flag, (typ, default, text) in options.items():
        ap.add_argument(flag, type=typ, default=default, help=text, **({"nargs": "*"} if flag == "--env" else {}))
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    env = dict(kv.split("=", 1) for kv in a.env)
    env.setdefault("SA_TRAINER_FREECAM", "1")
    idx = [int(s) for s in a.places.split(",") if s != ""] or list(range(len(PLACES)))
    moved = {int(s) for s in a.moved.split(",") if s != ""}
    t0 = time.time()
    summ = open(os.path.join(a.out, "summary.txt"), "a")

    def log(s):
        line = "%6.0f %s" % (time.time() - t0, s)
        print(line, flush=True)
        summ.write(line + "\n")
        summ.flush()

    g = HiddenGame(a.exe, a.iso, a.data, a.port, env=env, keep=True, work=os.path.join(a.out, "work"), prefix="lodcheck_", timeout=60.0)
    rig = Rig(g, a.out, a.shots, log)
    try:
        if not g.wait(1200) or not g.wait_player(600):
            log("the game never got to a player")
            return 2
        g.skip_cutscenes(300.0)
        time.sleep(20.0)  # the new game's first seconds: a teleport during the intro is overwritten by the start
        log("env %s" % env)
        log("start: " + rig.cmd("trainer area") + " " + rig.cmd("trainer status")[:120])
        for c in ("trainer god 1", "trainer time 12 0 freeze", "trainer weather 1"):
            rig.cmd(c)
        log("drawdist: " + rig.cmd("drawdist")[:300])
        cfgs = [c.split(":") for c in a.cfgs.split(",")]  # NAME:LOD:VIEW, set live with `setting` (percent)
        for i in idx:
            name, x, y, z = PLACES[i]
            log("== %d %s (%.0f, %.0f, %.0f)" % (i, name, x, y, z))
            rig.cmd("trainer freecam 0")
            for attempt in range(3):
                rig.cmd("trainer tp %.1f %.1f %.1f" % (x, y, z + 3.0), 60.0)
                time.sleep(3.0)
                m = re.search(r"pos=([-0-9.]+),([-0-9.]+)", rig.cmd("trainer status"))
                if m and abs(float(m.group(1)) - x) < 30 and abs(float(m.group(2)) - y) < 30:
                    break
                log("  teleport did not stick (%s), again" % (m.group(0) if m else "?"))
            t1 = time.time() - 3.0
            time.sleep(2.5)
            rig.cmd("trainer freecam 1")
            time.sleep(0.5)
            p = rig.fcpos()
            if not p:
                log("  no free camera")
                continue
            rig.pitch_to(-0.05)
            rig.cfg = cfgs[0][0]
            rig.set_cfg(cfgs[0])
            rig.check(name, "tp+3s", "low", p[3])  # right after the teleport: models and collision are still arriving
            time.sleep(max(0.0, a.settle - (time.time() - t1)))
            ground = rig.fcpos()[2]
            for cfg in cfgs:
                rig.set_cfg(cfg)
                time.sleep(a.cfg_wait)
                for hname, hz, pit in (("low", ground, -0.05), ("high", ground + a.high - 3.0, -0.2)):
                    rig.goto_z(hz)
                    rig.pitch_to(pit)
                    time.sleep(2.0)
                    for yaw in HEADINGS[:a.headings]:
                        rig.turn_to(yaw)
                        time.sleep(1.0)
                        row = rig.check(name, "still", hname, yaw)
                        rig.shot(name, row, "still_" + cfg[0])
            if i in moved:
                for cfg in [c for c in cfgs if c[0] in a.moved_cfgs.split(",")]:
                    rig.set_cfg(cfg)
                    rig.goto_z(ground + a.high - 3.0)
                    rig.turn_to(HEADINGS[0])
                    rig.pitch_to(0.0)
                    rig.cmd("trainer fcin 1 0 0 0 0 1")
                    time.sleep(a.fly / 60.0)
                    rig.stop()
                    for wait, tag in ((0.2, "moved+0s"), (3.0, "moved+3s"), (5.0, "moved+8s")):
                        time.sleep(wait)
                        p2 = rig.fcpos()
                        row = rig.check(name, tag, "high", p2[3] if p2 else 0.0)
                        rig.shot(name, row, tag + "_" + cfg[0])
                    rig.turn_to(HEADINGS[2])  # and back, to where the next row starts
                    rig.cmd("trainer fcin 1 0 0 0 0 1")
                    time.sleep(a.fly / 60.0)
                    rig.stop()
                    time.sleep(6.0)
                rig.pitch_to(-0.05)
            if g.proc.poll() is not None:
                log("the game exited (%s)" % g.proc.returncode)
                return 1
        rows = rig.rows
        keys = ["houses", "near_on_near", "near_on_lod", "near_on_none", "near_nosupport", "far_on_near", "far_on_lod", "far_on_none", "far_nosupport"]
        for cfgn in [c[0] for c in cfgs]:
            for w in sorted({r["when"] for r in rows}):
                for hh in ("low", "high"):
                    rs = [r for r in rows if r["cfg"] == cfgn and r["when"] == w and r["height"] == hh]
                    if rs:
                        log("TOTAL %-7s %-9s %-4s checks=%d %s" % (cfgn, w, hh, len(rs), " ".join("%s=%d" % (k, sum(r.get(k, 0) for r in rs)) for k in keys)))
        log("drawdist end: " + rig.cmd("drawdist")[:400])
    finally:
        summ.close()
        g.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
