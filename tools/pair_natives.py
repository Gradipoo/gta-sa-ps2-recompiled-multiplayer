#!/usr/bin/env python3
"""Paired fps measurement of live switches in one hidden game: at three places, legs with the new side and the old side in turns
(new old, old new, new old ...), and the difference of each pair with its spread.

    python tools/pair_natives.py --exe build/sa.exe --iso SA.iso --data EMPTY_DIR --out legs.json
        --side "gifchain on|off" [--side "natives visible on|off" ...] [--pairs 8] [--places SF,LV,LS] [--alone] [--self-test]

--side: a control command with the new and the old word separated by '|'; given several times, all of them change together.
--alone: after that each --side on its own too, the others on their new word (with two or more sides).
One picture per place and side after the legs, same camera, to compare by eye: <out>_shots/SF_new.png, SF_old.png ... (all sides
switched together); --shots DIR: elsewhere. Never inside the repository: pictures of the game do not belong there.
--self-test: checks the numbers offline, no game. --dry-run: prints the game time the same arguments would need, no game.
Printed per place: mean and median of new minus old, in ms and % of the old leg, the standard deviation over the pairs, the 95 %
interval of the mean (Student's t) and the pairs. A place where CJ is not where he was put counts as invalid. Other live tools:
ab_runtime.py (scenes, means per side), ab_setting.py (a setting). Exit 1: a place was invalid or a command refused; 3: test budget."""
import json
import math
import os
import re
import statistics
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402

PLACES = {"SF": (-2000.0, 150.0, 28.5), "LV": (2050.0, 1300.0, 11.5), "LS": (1960.0, -1755.0, 14.0)}
KEYS = ("game_ms", "worker_ms", "game_fps")
SETTLE, LEG, SKIP = 20.0, 8.0, 2.0  # seconds: after a jump, a leg, its start that does not count
BOOT = 75.0                         # about what the start and the end take (for the estimate)
MOVED = 15.0                        # metres
# Student's t, 95 % two-sided, by degrees of freedom
T95 = (12.706, 4.303, 3.182, 2.776, 2.571, 2.447, 2.365, 2.306, 2.262, 2.228, 2.201, 2.179, 2.160, 2.145, 2.131, 2.120, 2.110, 2.101,
       2.093, 2.086, 2.080, 2.074, 2.069, 2.064, 2.060, 2.056, 2.052, 2.048, 2.045, 2.042)


def t95(df):
    return T95[df - 1] if df <= len(T95) else 1.96 + 2.5 / df  # (a little wide, never narrow)


def side_commands(side):
    """'gifchain on|off' -> ('gifchain on', 'gifchain off')"""
    words = side.split()
    at = [i for i, w in enumerate(words) if "|" in w]
    if len(at) != 1 or words[at[0]].count("|") != 1 or not all(words[at[0]].split("|")):
        raise ValueError("--side %r: one word of the form new|old expected" % side)
    return tuple(" ".join(words[:at[0]] + [w] + words[at[0] + 1:]) for w in words[at[0]].split("|"))


def leg_order(pairs):
    """the legs, pair by pair: new old, old new, new old ... (ABBA)"""
    return [(p, s) for p in range(pairs) for s in (("new", "old") if p % 2 == 0 else ("old", "new"))]


def pair_stats(values):
    """mean, median, standard deviation (n - 1) and the 95 % interval of the mean; the last three need two values"""
    n = len(values)
    if not n:
        return {"n": 0}
    out = {"n": n, "mean": statistics.mean(values), "median": statistics.median(values)}
    if n > 1:
        sd = statistics.stdev(values)
        half = t95(n - 1) * sd / math.sqrt(n)
        out.update(sd=sd, lo=out["mean"] - half, hi=out["mean"] + half)
    return out


def pair_table(legs, key):
    """legs: [{'pair', 'side', key: mean}] -> (old mean, new mean, stats of new - old, stats of it in % of the old leg); only whole pairs"""
    by = {}
    for leg in legs:
        by.setdefault(leg["pair"], {})[leg["side"]] = leg[key]
    whole = [v for _, v in sorted(by.items()) if len(v) == 2 and v["old"] > 0]
    if not whole:
        return None
    diff = [v["new"] - v["old"] for v in whole]
    return (statistics.mean(v["old"] for v in whole), statistics.mean(v["new"] for v in whole), pair_stats(diff),
            pair_stats([100.0 * d / v["old"] for d, v in zip(diff, whole)]))


def line(key, table):
    old, new, ms, pct = table
    text = "  %-9s old %7.2f  new %7.2f  " % (key, old, new)
    for s, unit in ((ms, ""), (pct, " %")):
        text += "| mean %+.2f%s median %+.2f%s" % (s["mean"], unit, s["median"], unit)
        if "sd" in s:
            text += " sd %.2f 95%% %+.2f..%+.2f " % (s["sd"], s["lo"], s["hi"])
    return text + "| %d pairs" % ms["n"]


def moved(status, place):
    """how far (metres) the `trainer status` reply has CJ from where he was put; None: no position in it"""
    m = re.search(r"pos=(-?[\d.]+),(-?[\d.]+),(-?[\d.]+)", status)
    return math.dist([float(x) for x in m.groups()], place) if m else None


def offline_checks():
    c = gamectl.Checks()
    c(side_commands("natives visible on|off") == ("natives visible on", "natives visible off"), "a side's two commands")
    c(side_commands("perfab all 1|0") == ("perfab all 1", "perfab all 0"), "with other words")
    for bad in ("gifchain", "a|b c|d", "x on|", "x a|b|c"):
        try:
            side_commands(bad)
            c(False, "refused: %r" % bad)
        except ValueError:
            c(True, "refused: %r" % bad)
    c([s for _, s in leg_order(4)] == ["new", "old", "old", "new", "new", "old", "old", "new"], "ABBA order")
    s = pair_stats([1.0, 2.0, 3.0, 4.0])  # by hand: sd 1.290994, t(3) 3.182, half 2.053972
    c(abs(s["mean"] - 2.5) < 1e-9 and s["median"] == 2.5 and abs(s["sd"] - 1.290994) < 1e-5, "mean, median, sd")
    c(abs(s["lo"] - 0.446028) < 1e-4 and abs(s["hi"] - 4.553972) < 1e-4, "95 % interval")
    c("sd" not in pair_stats([1.0]) and pair_stats([]) == {"n": 0}, "one value has no spread, none has nothing")
    c(all(a > b for a, b in zip(map(t95, range(1, 200)), map(t95, range(2, 201)))) and 1.96 < t95(60) < 2.05, "t falls towards 1.96")
    legs = [{"pair": p, "side": side, "game_ms": 10.0 + p + (-0.5 if side == "new" else 0.0)} for p, side in leg_order(6)]  # the scene gets heavier
    old, new, ms, pct = pair_table(legs, "game_ms")
    c(abs(ms["mean"] + 0.5) < 1e-9 and ms["sd"] < 1e-9 and abs(new - old + 0.5) < 1e-9, "a drift of the scene is not spread of the pairs")
    c(abs(pct["mean"] - statistics.mean(-50.0 / (10 + p) for p in range(6))) < 1e-9, "percent of each pair's old leg")
    c(pair_table(legs[:-1], "game_ms")[2]["n"] == 5, "half a pair is left out")
    c(pair_table([], "game_ms") is None, "no legs")
    c(moved("ok pos=2050.0,1300.0,11.5 hp=100", PLACES["LV"]) == 0.0 and moved("ok pos=-2600.0,600.0,14.0", PLACES["SF"]) > MOVED, "CJ's place")
    c(moved("error", PLACES["LV"]) is None, "no position")
    here = os.path.dirname(os.path.abspath(__file__))
    c(path_within(os.path.join(here, "x", "y.png"), here) and path_within(here, here), "inside a folder")
    c(not path_within(here + "_shots", here) and not path_within(os.path.dirname(here), here), "beside and above it")
    print("self-test: %s" % ("%d failed" % len(c.fails) if c.fails else "ok"))
    return 1 if c.fails else 0


def path_within(path, folder):
    """whether `path` lies in `folder` (or is it)"""
    path, folder = (os.path.normcase(os.path.realpath(p)) for p in (path, folder))
    return path == folder or path.startswith(folder + os.sep)


def other_game():
    """a game is running already (Windows; elsewhere the control ports tell gamectl)"""
    if os.name != "nt":
        return False
    out = subprocess.run(["tasklist", "/FI", "IMAGENAME eq sa.exe", "/NH"], capture_output=True, text=True).stdout
    return "sa.exe" in out.lower()


def main():
    if "--self-test" in sys.argv:
        return offline_checks()
    parser = gamectl.hidden_parser(__doc__.replace("%", "%%"), 48914, keep=True, save="outside")
    parser.add_argument("--side", action="append", default=[], metavar='"COMMAND new|old"')
    parser.add_argument("--alone", action="store_true")
    parser.add_argument("--pairs", type=int, default=8)
    for option, default in (("--places", "SF,LV,LS"), ("--shots", "")):
        parser.add_argument(option, default=default)
    parser.add_argument("--out", required=True, help="the raw legs (JSON)")
    parser.add_argument("--env", action="append", default=[], metavar="NAME=VALUE")
    parser.add_argument("--dry-run", action="store_true")
    a = parser.parse_args()
    try:
        sides = [side_commands(s) for s in a.side]
        places = [(p, PLACES[p]) for p in a.places.split(",")]
    except (ValueError, KeyError) as e:
        parser.error(str(e))
    if not sides or a.pairs < 1:
        parser.error("--side is needed, and at least one pair")
    shots = os.path.abspath(a.shots or os.path.splitext(a.out)[0] + "_shots")
    if path_within(shots, os.path.dirname(os.path.dirname(os.path.abspath(__file__)))):
        parser.error("the pictures would go into the repository (%s): give an --out or --shots outside it" % shots)
    sets = [("all" if len(sides) > 1 else a.side[0], list(range(len(sides))))]
    if a.alone and len(sides) > 1:
        sets += [(a.side[i], [i]) for i in range(len(sides))]
    need = BOOT + len(places) * (SETTLE + 3.0 + 2 * (SKIP + 1.0) + len(sets) * a.pairs * 2 * (LEG + 0.2))
    print("about %.1f minutes of game: %d places, %d sets, %d pairs each" % (need / 60, len(places), len(sets), a.pairs), flush=True)
    if a.dry_run:
        return 0
    if other_game():
        sys.exit("a game (sa.exe) is running: not started")
    env = dict(gamectl.PERF_ENV, SA_ANIM_NODE_NATIVE="1", SA_ANIM_BLEND_NATIVE="1", SA_PARTICLES_NATIVE="1", PS2X_GIF_CHAIN_ASYNC="1")  # off by default: installed here so both sides exist
    env.update(e.split("=", 1) for e in a.env)
    results, bad = [], []
    deadline = time.time() + 1.5 * need + 120
    with gamectl.HiddenGame(a.exe, a.iso, a.data, a.port, prefix="pair_", save=a.save, env=env, keep=a.keep,
                            ini_lines=["display.frame_cap=0", "display.vsync=0"]) as g:
        if os.name == "nt":  # BELOW_NORMAL_PRIORITY_CLASS
            import ctypes
            ctypes.windll.kernel32.SetPriorityClass(ctypes.c_void_p(int(g.proc._handle)), 0x4000)

        def ask(command):
            reply = g.send(command, 60)
            if not reply.startswith("ok"):
                sys.exit("%s -> %s" % (command, reply))
            return reply

        def switch(which, new):
            """these sides to their new or old word, every other side to its new one"""
            for i, (on, off) in enumerate(sides):
                ask(on if new or i not in which else off)

        g.boot()
        time.sleep(3.0)
        for command in ("trainer god 1", "trainer neverwanted 1", "trainer wanted 0", "timing cap 0", "trainer weather 1", "trainer lockweather 1",
                        "trainer time 12 0 freeze"):  # before the first jump: CJ must not die on the way
            reply = g.send(command, 60)
            if not reply.startswith("ok"):
                print("WARNING: %s -> %s" % (command, reply[:120]), flush=True)
        for on, off in sides:  # an unknown piece is answered with the unchanged state ("ok touch=1 ..."): nothing would be measured
            first, second = ask(off), ask(on)
            print("%s -> %s\n%s -> %s" % (off, first, on, second), flush=True)
            if first == second and first.strip() != "ok":
                sys.exit("%r and %r leave the same state: nothing to measure" % (on, off))
        for name, at in places:
            ask("trainer tp %g %g %g 0" % at)
            time.sleep(SETTLE)
            for label, which in sets:
                legs, away = [], None
                for pair, side in leg_order(a.pairs):
                    if time.time() > deadline:
                        sys.exit("took too long: stopped")
                    switch(which, side == "new")
                    start = time.time()
                    time.sleep(SKIP)
                    rows = []
                    while time.time() - start < LEG - 0.5:  # (`perf` speaks of the second before it)
                        time.sleep(1.0)
                        rows.append({k: float(v) for k, v in g.perf().items() if k in KEYS})
                    legs.append(dict({k: statistics.mean(r[k] for r in rows) for k in KEYS}, pair=pair, side=side, samples=rows))
                    if side == leg_order(a.pairs)[2 * pair + 1][1]:  # the pair's second leg
                        far = moved(g.send("trainer status", 20), at)
                        if far is None or far > MOVED:
                            away = "CJ is not where he was put (%s)" % ("no position" if far is None else "%.0f m away" % far)
                            break
                switch([], True)
                results.append({"place": name, "set": label, "invalid": away, "legs": legs})
                with open(a.out, "w", encoding="utf-8") as fh:
                    json.dump({"sides": a.side, "pairs": a.pairs, "results": results}, fh, indent=1)
                print("%s, %s%s" % (name, label, "  INVALID: " + away if away else ""), flush=True)
                if away:
                    bad.append(name)
                    break
                for key in KEYS:
                    print(line(key, pair_table(legs, key)), flush=True)
            else:  # (the place is valid) the pictures, outside the measured time
                os.makedirs(shots, exist_ok=True)
                for side in ("new", "old"):
                    switch(range(len(sides)), side == "new")
                    time.sleep(SKIP)
                    path = os.path.join(shots, "%s_%s.png" % (name, side))
                    reply = g.send("screenshot " + path, 30)
                    print("  picture %s%s" % (path, "" if reply.startswith("ok") else ": " + reply), flush=True)
                switch([], True)
        print("switches at the end: %s" % " | ".join(g.send(s.split()[0], 20) for s in dict.fromkeys(x.split()[0] for x in a.side)), flush=True)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
