#!/usr/bin/env python3
"""Cars that stand in each other, in a wall or over nothing, from a SA_CARPILE_LOG file (src/game/sa_popspawn_pile.inl).

    python3 tools/carpile_report.py [-v] run.log [run2.log ...]

Per file: new cars (gen = the traffic generator, other = parked cars, scripts), how many of them were put into another car (their
collision boxes cut by more than DEEP metres), how many of those still are 2 s later, how many had no ground under them or a wall
through them, and the share of all car samples that cut another car. The 15 game seconds after a far jump of the player are left out.
-v names each case.
"""
import sys

DEEP = 0.4
# trailers and what pulls them, trains: they touch by design
JOINED = {403, 435, 449, 450, 514, 515, 525, 531, 537, 538, 552, 569, 570, 583, 584, 590, 591, 606, 607, 608, 610, 611}


def corners_axes(c):
    """(centre, axes, half sizes) of a car's box"""
    lo, hi = c["box"][:3], c["box"][3:]
    ax = c["axes"]
    mid = [(a + b) / 2 for a, b in zip(lo, hi)]
    return [c["pos"][i] + sum(ax[k][i] * mid[k] for k in range(3)) for i in range(3)], ax, [(b - a) / 2 for a, b in zip(lo, hi)]


def depth(a, b):
    """how deep two boxes cut each other, in metres (0: not): the least overlap over the separating axes of both boxes' faces"""
    if sum((p - q) ** 2 for p, q in zip(a["pos"], b["pos"])) > 225:
        return 0.0
    ca, aa, ha = corners_axes(a)
    cb, ab, hb = corners_axes(b)
    d = [q - p for p, q in zip(ca, cb)]
    best = 1e9
    for ax in aa + ab:
        ra = sum(h * abs(sum(x * y for x, y in zip(ax, u))) for h, u in zip(ha, aa))
        rb = sum(h * abs(sum(x * y for x, y in zip(ax, u))) for h, u in zip(hb, ab))
        best = min(best, ra + rb - abs(sum(x * y for x, y in zip(ax, d))))
        if best <= 0:
            return 0.0
    return best


def log_frames(path):
    ms, player, cars = None, None, []
    for line in open(path):
        w = line.split()
        try:
            if w[0] == "F":
                if ms is not None:
                    yield ms, player, cars
                ms, player, cars = float(w[1]), [float(x) for x in w[3:6]], []
            elif w[0] in "NC" and len(w) == 28:
                f = [float(x) for x in w[10:]]
                cars.append({"new": w[0] == "N", "id": (int(w[1]), int(w[2]), int(w[3])), "src": int(w[4]), "model": int(w[5]),
                             "seen": w[7] == "1", "ground": int(w[8]), "wall": int(w[9]), "pos": f[:3], "axes": [f[3:6], f[6:9], f[9:12]], "box": f[12:18]})
        except (ValueError, IndexError):
            continue  # the last line of a game that was stopped


def report(path, verbose):
    n = {"gen": 0, "other": 0}
    cut = {"gen": 0, "other": 0}
    still = {"gen": 0, "other": 0}
    seen_cut = noground = wall = tilted = samples = in_car = 0
    watch, last, skip_to, played = {}, None, 0.0, 0.0
    prev = None
    for ms, player, cars in log_frames(path):
        if last and sum((a - b) ** 2 for a, b in zip(last, player)) > 200 ** 2:
            skip_to = ms + 15000
        last = player
        if ms < skip_to or ms < 15000:
            prev = ms
            continue
        played += ms - prev if prev else 0
        prev = ms
        cars = [c for c in cars if c["model"] not in JOINED and c["box"][4] > c["box"][1]]
        deep = {}
        for i, a in enumerate(cars):
            for b in cars[i + 1:]:
                d = depth(a, b)
                if d > DEEP:
                    for p, q in ((a, b), (b, a)):
                        if d > deep.get(p["id"], (0,))[0]:
                            deep[p["id"]] = (d, q)
        for c in cars:
            kind = "gen" if c["src"] == 1 else "other"
            hit = deep.get(c["id"])
            samples += 1
            in_car += hit is not None
            tilted += c["axes"][2][2] < 0.7
            if c["new"]:
                n[kind] += 1
                noground += c["ground"] == 1
                wall += c["wall"] == 0
                if hit:
                    cut[kind] += 1
                    seen_cut += c["seen"]
                    watch[c["id"]] = ms
                if verbose and (hit or c["ground"] == 1 or c["wall"] == 0):
                    print("   %7.1f s %s model %d at %.0f %.0f %.1f%s ground %d wall %d %s" % (ms / 1000, kind, c["model"], *c["pos"], " in view" if c["seen"] else "", c["ground"], c["wall"],
                          "in %s %d by %.1f m (dz %.1f)" % ("gen" if hit[1]["src"] == 1 else "other", hit[1]["model"], hit[0], c["pos"][2] - hit[1]["pos"][2]) if hit else ""))
            elif c["id"] in watch and ms - watch[c["id"]] >= 2000:
                still[kind] += hit is not None
                del watch[c["id"]]
    m = played / 60000 or 1
    print("%-28s %5.1f min  new %4d + %3d  in a car %3d + %2d (%.2f /min, %d in view)  2 s later %3d + %2d  no ground %3d  wall %3d  samples in a car %.2f%%  tilted %.2f%%  cars %.1f" % (
        path.replace("\\", "/").split("/")[-1], played / 60000, n["gen"], n["other"], cut["gen"], cut["other"], sum(cut.values()) / m, seen_cut, still["gen"], still["other"], noground, wall,
        100.0 * in_car / max(1, samples), 100.0 * tilted / max(1, samples), samples / max(1, played / 100)))


if __name__ == "__main__":
    args = [a for a in sys.argv[1:] if a != "-v"]
    if not args:
        sys.exit(__doc__)
    for p in args:
        report(p, "-v" in sys.argv)
