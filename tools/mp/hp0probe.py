#!/usr/bin/env python3
"""hp0probe.py [REPO] [--late]: where does a puppet's hp read 0? Like lookdrain.py (host hosts; joiner joins during its intro
cutscene), but samples 'puppet list' hp, the host's real health (GET_CHAR_HEALTH 0226 on its player) and the joiner's own health
at each stage, and takes screenshots. --late: the joiner skips its cutscenes first, then joins (control: no mid-cutscene join)."""
import os, re, sys, time
args = [a for a in sys.argv[1:] if not a.startswith("--")]
LATE = "--late" in sys.argv
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import paths  # noqa: E402  (tools/mp/paths.py: repo, exe, iso, runs, ports)
import netview  # noqa: E402  (tools/netview.py)
paths.no_portmap()
REPO = paths.repo()
paths.gamectl(REPO)
from gamectl import HiddenGame  # noqa: E402
iso = paths.iso(REPO)
run = os.path.join(paths.runs(), time.strftime("%Y%m%d-%H%M%S") + ("-hp0late" if LATE else "-hp0"))
os.makedirs(os.path.join(run, "shots"))
def mk(i):
    data = os.path.join(run, "data", "c%d" % i)
    for sub in ("cache", "mc0", "mc1"):
        os.makedirs(os.path.join(data, sub))
    return HiddenGame(paths.exe(REPO), iso, data, paths.port(47970) + i, keep=True, work=os.path.join(run, "c%d" % i), kept_note=None, timeout=60.0)
def ovl(g):
    return (g.send("hotreload overlay", 10) or "").split(" first words")[0].replace("overlay", "").strip()
def text(g):
    with open(g.log_path, errors="replace") as fh:
        return fh.read()
def hp(g):
    try:
        r = g.send("native 01F5 0 $", 10)
        h = r.split()[1].split("(")[0]
        return g.send("native 0226 %s $" % h, 10).strip()[:40]
    except Exception as e:  # noqa: BLE001
        return "err " + type(e).__name__
def pl(g):
    r = netview.puppets(g) or ""
    return re.findall(r"hp=(-?[\d.]+)", r), (re.findall(r"veh=(\w+)", r) or [None])[0]
def snap(tag, host, j):
    dead = [h for h in pl(j)[0] + pl(host)[0] if float(h) <= 0]
    if dead and tag in ("+30s", "+60s"):
        FAILS.append("%s: dead puppet(s) %s" % (tag, dead))
    row = {"host_own_hp": hp(host), "joiner_own_hp": hp(j), "joiner_sees_host_puppet(hp,veh)": pl(j), "host_sees_joiner_puppet": pl(host), "joiner_overlay": ovl(j)}
    print(("[%5.0fs] %s: " % (time.time() - T0, tag)) + str(row), flush=True)
games = []
rc = 2
FAILS = []
T0 = time.time()
try:
    host = mk(0); games.append(host)
    time.sleep(2)
    j = mk(1); games.append(j)
    assert host.wait(900) and host.wait_player(900), "host boot"
    host.skip_cutscenes(240)
    time.sleep(3)
    print("host:", host.send("net host %d %s" % (paths.port(7780), netview.CODE), 20), flush=True)
    assert j.wait(900), "joiner boot"
    if LATE:
        assert j.wait_player(900)
        j.skip_cutscenes(300)
        time.sleep(3)
    else:
        t0 = time.time()
        while ovl(j) != "cutscene.nm" and time.time() - t0 < 600:
            time.sleep(1)
    snap("before join", host, j)
    print("join:", j.send("net join 127.0.0.1:%d %s" % (paths.port(7780), netview.CODE), 20), flush=True)
    time.sleep(10)
    snap("join+10s", host, j)
    if not LATE:
        j.wait_player(300)
        j.skip_cutscenes(300)
    if "--rebuild" in sys.argv:
        print("host own-character list:", host.send("puppet self", 20), flush=True)
        names = (host.send("puppet self", 20) or "").split("characters:")[-1].split()
        print("joiner puppet self ->", j.send("puppet self " + (names[1] if len(names) > 1 else "cj"), 60), flush=True)
        for k in range(6):
            time.sleep(2)
            snap("after joiner own-character change +%ds" % (2 * k + 2), host, j)
    for tag, d in (("after cutscene +5s", 5), ("+30s", 25), ("+60s", 30)):
        time.sleep(d)
        snap(tag, host, j)
    j.send("screenshot " + os.path.join(run, "shots", "joiner.png"), 120)
    host.send("screenshot " + os.path.join(run, "shots", "host.png"), 120)
    rc = 1 if FAILS else 0
    print("PASS" if rc == 0 else "FAIL: " + "; ".join(FAILS), "run:", run, flush=True)
except Exception as e:  # noqa: BLE001
    print("error:", type(e).__name__, e, "run:", run, flush=True)
finally:
    for g in games:
        for f in (lambda: g.send("net leave", 10), g.stop, g.close):
            try:
                f()
            except Exception:  # noqa: BLE001
                pass
sys.exit(rc)
