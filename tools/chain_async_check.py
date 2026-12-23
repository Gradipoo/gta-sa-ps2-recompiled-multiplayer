#!/usr/bin/env python3
"""Hidden-run proof of the asynchronous VIF1 chain walk (PS2X_CHAIN_ASYNC, docs/PERFORMANCE.md): every chain is walked at the kick
and once more on the walk's thread while the game goes on, and the two are compared byte for byte. The GIF channel's texture chains
(PS2X_GIF_CHAIN_ASYNC) are among them, counted on their own too.

    python3 tools/chain_async_check.py --exe build/sa --iso SA.iso --data EMPTY_DIR [--port 48700] [--delay 10000]
                                       [--only teleports,streets,interiors,clothes,missions,schools,newgame] [--missions 11,73,66] [--env NAME=VALUE ...]

A difference is guest memory that somebody changed between the kick and the end of the walk. --delay: each walk starts that many
microseconds after its kick, about as long as the PS2's own DMA would still be reading: a much harder test than the walk alone.
--cap 0 (the default): no frame cap, so that the game never sleeps and builds its next frame while the walk is still to come.
One game at a time, all but newgame from a test save (every start is also a save load). teleports: --rounds times between three
cities, with the number of VU1 programs per frame; --env PS2X_CHAIN_ASYNC=1 (or 0) plays the parts without the compare. streets: teleports, driving, weather. models: cars and peds of --mods
(only with --only models). interiors: in and out of buildings. clothes: barber, clothes shop, tattoos, wardrobe. missions: started by number, the opening scene watched.
schools: the driving and the flying school, started by number. newgame: the opening scenes. Exit 1 on a difference, a fault, or a part that compared no walks."""
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402
from dress_check import PLACES, dress, price_list  # noqa: E402
from interior_check import TOUR, ask, fault, visit  # noqa: E402
from mission_start_check import scripts, start_mission  # noqa: E402

COMPARED = re.compile(r"\[chain\] verify: (\d+) asynchronous walks compared, (\d+) differed.*?GIF chains: (\d+)")
DIFFERS = "[chain] verify: asynchronous walk differs"
KICKS = re.compile(r"\[chain\] VIF1 chain kicks: (\d+), (\d+) asynchronous.*?GIF chain kicks: (\d+), (\d+) asynchronous")


STREETS = ("teleports", "streets", "models")  # the parts that play out of doors


def totals(g):
    """(walks compared, differed, VIF1 chain kicks, asynchronous ones, GIF walks compared, GIF chain kicks, asynchronous ones) of this game so far"""
    compared = differed = kicks = asynchronous = lines = gif = gif_kicks = gif_async = 0
    with open(g.log_path, errors="replace") as fh:
        for line in fh:
            lines += DIFFERS in line
            if m := COMPARED.search(line):
                compared, differed, gif = int(m[1]), int(m[2]), int(m[3])
            elif m := KICKS.search(line):
                kicks, asynchronous = kicks + int(m[1]), asynchronous + int(m[2])
                gif_kicks, gif_async = gif_kicks + int(m[3]), gif_async + int(m[4])
    return compared, max(differed, lines), kicks, asynchronous, gif, gif_kicks, gif_async


def chain_streets(g, _a):
    for n, at in enumerate(TOUR):
        ask(g, "trainer weather %d" % (1, 8, 2, 9, 0)[n % 5])
        ask(g, "trainer tp %.1f %.1f %.1f" % at)
        time.sleep(7.0)
        ask(g, "trainer veh %d drive" % (411, 477, 560, 487, 522)[n % 5])
        ask(g, "key W down")
        time.sleep(8.0)
        ask(g, "key W up")
        ask(g, "trainer eject")
        if why := fault(g):
            return why
    return ""


def chain_teleports(g, a):
    """Round after round between three cities. A chain damaged by reused memory leaves the VU1's programs wrong for good: programs
    the native renderer knows nothing about run at every frame from then on (35 to 158 a frame were seen; 0 to 21 otherwise)"""
    worst = ""
    for n in range(a.rounds):
        for city, at in (("SF", "-2000 150 28"), ("LV", "2050 1300 11"), ("LS", "1960 -1755 14")):
            ask(g, "trainer tp " + at)
            time.sleep(5.0)
            rows = []
            for _ in range(8):
                rows.append({k: float(v) for k, v in re.findall(r"(\w+)=(-?[\d.]+)", ask(g, "perf"))})
                time.sleep(0.5)
            if why := fault(g):
                return why
            mid = {k: sorted(x.get(k, -1.0) for x in rows)[len(rows) // 2] for k in ("vu1_programs", "tex_uploads", "game_fps", "game_ms", "render_ms", "worker_ms")}
            print("    round %d %s: %s" % (n + 1, city, " ".join("%s %.1f" % kv for kv in mid.items())), flush=True)
            if not 0 <= mid["vu1_programs"] <= 30:
                worst = "vu1_programs %.0f in %s" % (mid["vu1_programs"], city)
    return worst


def models_status(g):
    text = ask(g, "vehfeat") + " " + ask(g, "moddraw")
    return {k: float(v) for k, v in re.findall(r"(\w+)=(-?[\d.]+)(?= |$)", text)}


def chain_models(g, a):
    """PC car and ped models (--mods): the marks for them are in the compare. Cars spawned, driven into things, blown up, removed,
    the models switched off and on while playing. off_frame: cars drawn with another frame's vehicle data"""
    ask(g, "trainer tp 1960 -1755 14")
    time.sleep(5.0)
    ask(g, "trainer veh 596")
    end = time.time() + 60
    while time.time() < end and models_status(g).get("marked", 0) < 100:
        time.sleep(2.0)
    if models_status(g).get("marked", 0) < 100:
        return "no PC model was drawn (--mods)"
    ask(g, "vehfeat clear")
    switched = os.path.basename(a.mods[0].rstrip("/"))
    cars = (411, 596, 560, 420, 416, 429, 521, 463, 477, 541, 407, 598)
    for n in range(a.rounds):
        for c, at in enumerate(("-2000 150 28", "2050 1300 11", "1960 -1755 14")):
            ask(g, "trainer tp " + at)
            time.sleep(4.0)
            for k in range(4):
                ask(g, "trainer veh %d%s" % (cars[(n * 5 + c * 4 + k) % len(cars)], " drive" if k == 3 else ""))
                time.sleep(0.7)
            ask(g, "vehfeat ind " + ("left", "right", "hazard")[c])
            for key in "WDWAS":
                ask(g, "key %s down" % key)
                time.sleep(1.5)
                ask(g, "key %s up" % key)
            ask(g, "trainer eject")
            if c == 0:
                ask(g, "mods %s %s" % ("enable" if n % 2 else "disable", switched))
                ask(g, "mods reload")
            elif c == 1:
                for what in ("off", "on", "peds off", "peds on"):
                    ask(g, "moddraw " + what)
                    time.sleep(0.7)
            else:
                ask(g, "native 0247 %d" % cars[n % 4])  # REQUEST_MODEL, LOAD_ALL_MODELS_NOW
                ask(g, "native 038B")
                time.sleep(2.0)
                r = re.search(r"ok (\d+)", ask(g, "native 00A5 %d 1966.0f -1752.0f 14.0f $" % cars[n % 4]))  # CREATE_CAR
                for d in range(6) if r else ():  # DAMAGE_CAR_DOOR, then no health left: it burns and blows up
                    ask(g, "native 073C %s %d" % (r.group(1), d))
                if r:
                    ask(g, "native 0224 %s 0" % r.group(1))
            time.sleep(3.0)
            ask(g, "trainer clear 80")
            if why := fault(g):
                return why
    s = models_status(g)
    print("    " + " ".join("%s %g" % (k, s.get(k, -1)) for k in ("marked", "matched", "missed", "off_frame", "inexact", "worst_axis", "worst_depth", "wrong_model_parts",
                                                                  "id_unresolved", "id_mismatch", "id_hidden", "kick_views", "view_us", "view_us_max")), flush=True)
    # (a car whose matrix the game did not refresh for a frame counts too, 0.6% of the draws; a view of the wrong frame: every
    # third, --env SA_MODDRAW_ONEVIEW=1)
    if not s.get("matched", 0) > 100 or s["off_frame"] > 0.02 * s["matched"]:
        return "cars drawn with another frame's data"
    return "" if s.get("wrong_model_parts", 0) == s.get("id_mismatch", 0) == 0 else "parts of another model"


def chain_interiors(g, _a):
    for door in ("shop", "bar", "casino", "motel", "strip2"):
        if why := visit(g, door, lambda _n: None):
            print("    %s: %s" % (door, why), flush=True)
            if why := fault(g):
                return why
    return ""


def chain_clothes(g, a):
    goods = price_list(a.iso)
    for place in PLACES:
        pieces = [x for s in PLACES[place][1] for x in goods[s]]
        if why := dress(g, place, pieces[:: 4 if place == "wardrobe" else 2], 8):
            return why
    return ""


def chain_mission(number):
    def run(g, _a):
        if not start_mission(g, number):
            return "could not start mission %d" % number
        end = time.time() + 75
        while time.time() < end and not fault(g):
            if time.time() > end - 25:  # the scene watched, then skipped
                ask(g, "press Shift 150")
            time.sleep(2.0)
        return fault(g)
    return run


def chain_new_game(g, a):
    """The opening scenes watched for a while, skipped, then the first minutes (the scene's models freed, CJ dressed)"""
    if not g.wait(600.0):
        return "the game did not answer"
    ask(g, "timing cap %d" % a.cap)
    time.sleep(40.0)
    for _ in range(12):
        ask(g, "press Shift 150")
        time.sleep(2.5)
    time.sleep(40.0)
    return fault(g)


def school(number):
    """The lesson started by its mission number; Cross through its screens, then driving (flying) it"""
    def run(g, _a):
        if not start_mission(g, number):
            return "could not start the school"
        seen, end = set(), time.time() + 100
        while time.time() < end and not fault(g):
            ask(g, "press Shift 150")
            ask(g, "key W down")
            time.sleep(4.0)
            ask(g, "key W up")
            seen |= {n for n, v in scripts(g).items() if v[3]}
        print("    mission scripts seen: %s" % sorted(seen), flush=True)
        return fault(g) or ("" if seen else "no lesson ran")
    return run


def main():
    ap = gamectl.hidden_parser(__doc__, 48700, keep=True)
    ap.add_argument("--only", default="teleports,streets,interiors,clothes,missions,schools,newgame")
    ap.add_argument("--missions", default="11,73,66")
    ap.add_argument("--delay", type=int, default=10000)
    ap.add_argument("--mods", action="append", help="models: mod folders with PC car / ped models (copied, never changed)")
    ap.add_argument("--rounds", type=int, default=4)
    ap.add_argument("--cap", type=int, default=0)
    ap.add_argument("--env", action="append", default=[])
    a = ap.parse_args()
    games = []  # (name, save, parts)
    only = a.only.split(",")
    play = [(n, p) for n, p in (("teleports", chain_teleports), ("streets", chain_streets), ("models", chain_models), ("interiors", chain_interiors), ("clothes", chain_clothes)) if n in only]
    if play:
        games.append(("outside", "outside", play))
    if "missions" in only:
        games += [("mission %s" % m, "outside", [("", chain_mission(int(m)))]) for m in a.missions.split(",")]
    if "schools" in only:
        games += [(s, s, [("", school(m))]) for s, m in (("school-driving", 71), ("school-flying", 83))]
    if "newgame" in only:
        games.append(("new game", None, [("", chain_new_game)]))
    env = {"PS2X_CHAIN_ASYNC": "verify", "PS2X_GIF_CHAIN_ASYNC": "1", "PS2X_CHAIN_ASYNC_LOG": "1", "SA_VEHFEAT_FRAMECHECK": "1", "PS2X_HIDDEN_WINDOW": "1280x720"}
    if a.delay:
        env["PS2X_CHAIN_ASYNC_DELAY_US"] = str(a.delay)
    env.update(e.split("=", 1) for e in a.env)
    bad, walks = [], 0
    for name, save, parts in games:
        with gamectl.HiddenGame(a.exe, a.iso, a.data, a.port, mods=a.mods, env=env, keep=a.keep, prefix="chain_", save=save) as g:
            if save:
                g.boot()
                g.load_save()
                g.run("trainer god 1", "trainer neverwanted 1")
                ask(g, "timing cap %d" % a.cap)
            before = totals(g)
            if save:
                print("  %-26s %7d walks compared, %d differed (loading the save)" % (name, before[0], before[1]), flush=True)
            for part_name, part in parts:
                why = part(g, a) or fault(g)
                time.sleep(6.0)  # (the counters are printed every 5 s)
                now = totals(g)
                d = [n - b for n, b in zip(now, before)]
                before = now
                label = "%s: %s" % (name, part_name) if part_name else name
                # on the streets every frame kicks GIF chains: none compared there proves nothing about them
                gif_missing = not d[4] and (d[5] or part_name in STREETS) and env.get("PS2X_GIF_CHAIN_ASYNC", "1")[:1] != "0" and env["PS2X_CHAIN_ASYNC"] == "verify"
                print("  %-26s %7d walks compared, %d differed; VIF1: %d asynchronous, %d at the kick; GIF: %d asynchronous, %d at the kick, %d compared%s%s"
                      % (label, d[0], d[1], d[3], d[2] - d[3], d[6], d[5] - d[6], d[4], "  NO GIF WALK COMPARED" if gif_missing else "", "  " + why if why else ""), flush=True)
                if why or d[1] or not (d[0] and not gif_missing or env["PS2X_CHAIN_ASYNC"] != "verify"):
                    bad.append(label)
                    g.keep = True
                if why:
                    break
            walks += before[0]
            if before[1] and name not in bad:
                bad.append(name)
                g.keep = True
    print("chain_async_check: %s, %d walks compared (delay %d us)" % ("FAILED: " + "; ".join(bad) if bad else "ok", walks, a.delay))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
