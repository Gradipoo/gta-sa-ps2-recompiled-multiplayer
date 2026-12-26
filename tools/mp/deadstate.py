#!/usr/bin/env python3
"""deadstate.py [REPO]: kill the joiner, screenshot the host at +1/+3/+6/+10 s, log puppet state/hp/pos/revives."""
import math, os, re, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import paths  # noqa: E402  (tools/mp/paths.py: repo, exe, iso, runs, ports)
import netview  # noqa: E402  (tools/netview.py)
paths.no_portmap()
REPO = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 and not sys.argv[1].startswith("--") else paths.repo()
paths.gamectl(REPO)
from gamectl import HiddenGame  # noqa: E402
iso = paths.iso(REPO)
run = os.path.join(paths.runs(), time.strftime("%Y%m%d-%H%M%S") + "-deadstate")
shots = os.path.join(run, "shots"); os.makedirs(shots)
def mk(i):
    data = os.path.join(run, "data", "c%d" % i)
    for sub in ("cache", "mc0", "mc1"):
        os.makedirs(os.path.join(data, sub))
    return HiddenGame(paths.exe(REPO), iso, data, paths.port(48400) + i, keep=True, work=os.path.join(run, "c%d" % i), kept_note=None, timeout=60.0)
def handle(g):
    return g.send("native 01F5 0 $", 10).split()[1].split("(")[0]
def tp(g, x, y, z):
    g.send("native 00A1 %s %.2ff %.2ff %.2ff" % (handle(g), x, y, z), 10)
def own(g):
    h = handle(g)
    return (g.send("native 00A0 %s $ $ $" % h, 10) or "").strip(), (g.send("native 0226 %s $" % h, 10) or "").strip()
games = []
try:
    host = mk(0); games.append(host); time.sleep(2)
    j = mk(1); games.append(j)
    for g in games:
        assert g.wait(900) and g.wait_player(900), "boot"
        g.skip_cutscenes(240)
    time.sleep(3)
    tp(host, 2495.0, -1686.0, 13.4); tp(j, 2497.0, -1682.0, 13.4); time.sleep(4)
    print("host:", host.send("net host %d %s" % (paths.port(7796), netview.CODE), 20)); time.sleep(3)
    print("join:", j.send("net join 127.0.0.1:%d %s" % (paths.port(7796), netview.CODE), 20)); time.sleep(12)
    print("before: host list:", netview.puppets(host)); print("joiner own:", own(j))
    host.send("screenshot " + os.path.join(shots, "before.png"), 120)
    t0 = time.time()
    j.send("native 0223 %s 0" % handle(j), 10)
    for s in range(1, 16):
        while time.time() - t0 < s:
            time.sleep(0.05)
        L = netview.puppets(host) or ""
        host.send("screenshot " + os.path.join(shots, "dead_%02ds.png" % s), 120)
        m = re.search(r"pos=\S+ hp=\S+ .*?state=\d+ kills=\d+ revives=\d+", L)
        print("+%2ds t=%.1f host puppet: %s | joiner own: %s" % (s, time.time() - t0, m.group(0) if m else L[:300], own(j)), flush=True)
    print("run:", run)
finally:
    for g in games:
        for f in (lambda: g.send("net leave", 10), g.stop, g.close):
            try:
                f()
            except Exception:
                pass
