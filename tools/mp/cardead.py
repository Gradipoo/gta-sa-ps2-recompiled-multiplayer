#!/usr/bin/env python3
"""cardead.py: joiner gets into the nearest car, is killed in it, host's puppet of the joiner watched; then respawn + walk."""
import math, os, re, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import paths  # noqa: E402  (tools/mp/paths.py: repo, exe, iso, runs, ports)
import netview  # noqa: E402  (tools/netview.py)
paths.no_portmap()
REPO = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 and not sys.argv[1].startswith("--") else paths.repo()
paths.gamectl(REPO)
from gamectl import HiddenGame  # noqa: E402
iso = paths.iso(REPO)
run = os.path.join(paths.runs(), time.strftime("%Y%m%d-%H%M%S") + "-cardead")
shots = os.path.join(run, "shots"); os.makedirs(shots)
def mk(i):
    data = os.path.join(run, "data", "c%d" % i)
    for sub in ("cache", "mc0", "mc1"):
        os.makedirs(os.path.join(data, sub))
    return HiddenGame(paths.exe(REPO), iso, data, paths.port(48410) + i, keep=True, work=os.path.join(run, "c%d" % i), kept_note=None, timeout=60.0)
def handle(g):
    return g.send("native 01F5 0 $", 10).split()[1].split("(")[0]
def tp(g, x, y, z):
    g.send("native 00A1 %s %.2ff %.2ff %.2ff" % (handle(g), x, y, z), 10)
def own(g):
    h = handle(g)
    return (g.send("native 00A0 %s $ $ $" % h, 10) or "").strip(), (g.send("native 0226 %s $" % h, 10) or "").strip()
def hpof(o):
    m = re.search(r"(-?\d+)", o[1].split(" ", 1)[1] if " " in o[1] else "")
    return float(m.group(1)) if m else None
def lst(g):
    L = netview.puppets(g) or ""
    return L[5:520]
games = []
try:
    host = mk(0); games.append(host); time.sleep(2)
    j = mk(1); games.append(j)
    for g in games:
        assert g.wait(900) and g.wait_player(900), "boot"
        g.skip_cutscenes(240)
    time.sleep(3)
    tp(host, 2495.0, -1686.0, 13.4); tp(j, 2497.0, -1682.0, 13.4); time.sleep(4)
    print("host:", host.send("net host %d %s" % (paths.port(7797), netview.CODE), 20)); time.sleep(3)
    print("join:", j.send("net join 127.0.0.1:%d %s" % (paths.port(7797), netview.CODE), 20)); time.sleep(12)
    print("veh:", j.send("trainer veh 400 drive", 20)); time.sleep(6)
    print("joiner incar:", j.send("native 00DF %s" % handle(j), 10), "ctx:", j.send("ctx", 10))
    o = own(j)[0].split()
    tp(host, float(o[1]) - 3.0, float(o[2]) - 4.0, float(o[3])); time.sleep(3)
    print("before: host:", lst(host), "| joiner:", own(j))
    def cam():
        o = own(j)[0].split()
        x, y, z = float(o[1]), float(o[2]), float(o[3])
        host.send("native 015F %.2ff %.2ff %.2ff 0.0f 0.0f 0.0f" % (x + 5.0, y + 5.0, z + 1.5), 10)
        host.send("native 0160 %.2ff %.2ff %.2ff 2" % (x, y, z), 10)
    cam()
    host.send("screenshot " + os.path.join(shots, "before.png"), 120)
    t0 = time.time()
    j.send("native 0223 %s 0" % handle(j), 10)
    for s in range(1, 13):
        while time.time() - t0 < s:
            time.sleep(0.05)
        cam()
        host.send("screenshot " + os.path.join(shots, "dead_%02ds.png" % s), 120)
        j.send("screenshot " + os.path.join(shots, "joiner_%02ds.png" % s), 120)
        print("+%2ds host: %s | joiner: %s incar: %s" % (s, lst(host), own(j), j.send("native 00DF %s" % handle(j), 10)), flush=True)
    t0 = time.time()
    while time.time() - t0 < 60 and (hpof(own(j)) or 0) <= 0:
        time.sleep(2)
    time.sleep(8)
    time.sleep(10)
    tp(j, 2497.0, -1682.0, 13.4); tp(host, 2495.0, -1686.0, 13.4); time.sleep(10)
    print("respawned: host:", lst(host), "| joiner:", own(j), "incar:", j.send("native 00DF %s" % handle(j), 10))
    host.send("screenshot " + os.path.join(shots, "respawned.png"), 120)
    before = lst(host)
    j.send("key W down", 10); time.sleep(2.5); j.send("key W up", 10); time.sleep(3)
    print("after walk: host:", lst(host), "| joiner:", own(j))
    host.send("screenshot " + os.path.join(shots, "after_walk.png"), 120)
    print("run:", run)
finally:
    for g in games:
        for f in (lambda: g.send("net leave", 10), g.stop, g.close):
            try:
                f()
            except Exception:
                pass
