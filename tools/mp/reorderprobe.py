#!/usr/bin/env python3
"""reorderprobe.py: rubber-banding from out-of-order packets. 3 hidden games: host c0, walker c1, observer c2.
The walker runs forward (sprint) for WALK_S seconds while the host and the observer sample the walker's position as they
see it (net status, the last state received) and where its puppet stands (puppet list), every ~0.1 s.
A snapback is a sample where that position moves backwards along the run by more than BACK m.
SA_NET_TEST_REORDER=1 (set here unless REORDER=0) makes every receiver hold back every 10th State packet and deliver
it after the next 8, the way a network can deliver one packet late. Each game then logs "stale state applied" for every
older State packet it applied; with the switch on, any such line fails the check.
Exit 0 pass (no snapbacks) / 1 fail / 2 harness error."""
import math, os, re, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import paths  # noqa: E402
import netview  # noqa: E402  (tools/netview.py)
paths.no_portmap()
if os.environ.get("REORDER", "1") == "1":
    os.environ["SA_NET_TEST_REORDER"] = "1"
else:
    os.environ.pop("SA_NET_TEST_REORDER", None)
REPO = paths.repo()
paths.gamectl(REPO)
from gamectl import HiddenGame  # noqa: E402
iso = paths.iso(REPO)
PORT = paths.port(48420)
NET = paths.port(7798)
WALK_S = 16.0
RX0, RY, RZ = 2239.4, -1261.9, 24.0
SPEED = 6.0
BACK = 0.25
run = os.path.join(paths.runs(), time.strftime("%Y%m%d-%H%M%S") + "-reorder" + ("" if os.environ.get("SA_NET_TEST_REORDER") else "-off"))
os.makedirs(run)

def mk(i):
    data = os.path.join(run, "data", "c%d" % i)
    for sub in ("cache", "mc0", "mc1"):
        os.makedirs(os.path.join(data, sub))
    return HiddenGame(paths.exe(REPO), iso, data, PORT + i, keep=True, work=os.path.join(run, "c%d" % i), kept_note=None, timeout=60.0)

def handle(g):
    return g.send("native 01F5 0 $", 10).split()[1].split("(")[0]

WH = {}

def own_pos(g):
    if g not in WH:
        WH[g] = handle(g)
    r = g.send("native 00A0 %s $ $ $" % WH[g], 10) or ""
    v = re.findall(r"(-?\d+\.\d+)", r.split(" ", 1)[1] if " " in r else "")
    return tuple(float(x) for x in v[:3]) if len(v) >= 3 else None

def net_pos(g, pid):
    st = netview.status(g) or ""
    m = re.search(r"\| player %d active=1 puppet=(-?\d+) pos=(-?[\d.]+),(-?[\d.]+),(-?[\d.]+)" % pid, st)
    if not m:
        return None, None
    return int(m.group(1)), (float(m.group(2)), float(m.group(3)), float(m.group(4)))

def pup_pos(g, idx):
    r = netview.puppets(g) or ""
    m = re.search(r"\| %d ped=\S+ pos=(-?[\d.]+),(-?[\d.]+),(-?[\d.]+)" % idx, r)
    return tuple(float(v) for v in m.groups()) if m else None

JUMP = 20.0  # a step bigger than this is the walker's jump to the road arriving late, not a snapback

def analyse(tag, samples, ux, uy):
    """samples: list of (t, (x, y)). Drop the start until the walker has settled after its jump to the road
    (two consecutive samples within 60 m), then project onto the run direction (ux, uy) taken from the walker's own
    path. A snapback is a step backwards along that direction of more than BACK m."""
    pts = [(t, p) for t, p in samples if p]
    start = None
    for i in range(1, len(pts)):
        if math.dist(pts[i][1][:2], pts[i - 1][1][:2]) < 60:
            start = i - 1
            break
    if start is None:
        return None
    pts = pts[start:]
    if len(pts) < 4:
        return None
    prog = [p[0] * ux + p[1] * uy for _, p in pts]
    backs = [(pts[i][0], prog[i - 1] - prog[i]) for i in range(1, len(prog))
             if BACK < prog[i - 1] - prog[i] < JUMP]
    return {"tag": tag, "moved": prog[-1] - prog[0], "n": len(pts), "snaps": len(backs),
            "back_total": sum(b for _, b in backs), "back_max": max([b for _, b in backs] or [0.0]),
            "events": [(round(t, 2), round(b, 2)) for t, b in backs[:12]]}

def run_direction(samples):
    pts = [p for _, p in samples if p]
    for i in range(2, len(pts)):
        if math.dist(pts[i - 1][:2], pts[i - 2][:2]) < 60:
            dx, dy = pts[-1][0] - pts[i - 1][0], pts[-1][1] - pts[i - 1][1]
            L = math.hypot(dx, dy)
            return (dx / L, dy / L) if L > 3 else None
    return None

fails, games, rc = [], [], 2
out = open(os.path.join(run, "samples.csv"), "w")
out.write("t,who,kind,x,y,z\n")
try:
    host = mk(0); games.append(host); time.sleep(2)
    w = mk(1); games.append(w); time.sleep(2)
    o = mk(2); games.append(o)
    for g in games:
        assert g.wait(900) and g.wait_player(900), "boot"
        g.skip_cutscenes(240)
    time.sleep(3)
    for i, g in enumerate(games):
        g.send("native 00A1 %s %.2ff %.2ff 13.4f" % (handle(g), 2495.0 + 2 * i, -1682.0), 10)
    time.sleep(3)
    print("host:", host.send("net host %d %s" % (NET, netview.CODE), 20), flush=True); time.sleep(3)
    print("walker join:", w.send("net join 127.0.0.1:%d %s" % (NET, netview.CODE), 20), flush=True); time.sleep(3)
    print("observer join:", o.send("net join 127.0.0.1:%d %s" % (NET, netview.CODE), 20), flush=True); time.sleep(12)
    # which player id is the walker? the one whose net pos matches the walker's own pos
    wp = own_pos(w)
    wid = None
    st = netview.status(host) or ""
    for m in re.finditer(r"\| player (\d+) active=1 puppet=(-?\d+) pos=(-?[\d.]+),(-?[\d.]+)", st):
        if wp and math.hypot(float(m.group(3)) - wp[0], float(m.group(4)) - wp[1]) < 1.5:
            wid = int(m.group(1))
    print("walker id:", wid, "own:", wp, flush=True)
    assert wid is not None, "walker not seen by host"
    print("reorder switch:", os.environ.get("SA_NET_TEST_REORDER", "unset"), flush=True)
    # the walker is put on the road east of Grove St and moved straight along it at SPEED m/s by the probe,
    # so the run is the same every time (held keys did not move CJ reliably in hidden runs)
    wh = handle(w)
    x = RX0
    series = {"host_net": [], "host_pup": [], "obs_net": [], "obs_pup": [], "walker_own": []}
    t0 = time.time()
    rnd = 0
    last = time.time()
    while time.time() - t0 < WALK_S:
        t = time.time() - t0
        now = time.time()
        x += SPEED * (now - last)
        last = now
        w.send("native 00A1 %s %.3ff %.3ff %.3ff" % (wh, x, RY, RZ), 10)
        rnd += 1
        for name, g in (("host", host), ("obs", o)):
            idx, p = net_pos(g, wid)
            series[name + "_net"].append((t, p))
            pp = pup_pos(g, idx) if idx is not None and idx >= 0 else None
            series[name + "_pup"].append((t, pp))
            for kind, q in (("net", p), ("pup", pp)):
                if q:
                    out.write("%.2f,%s,%s,%.3f,%.3f,%.3f\n" % (t, name, kind, q[0], q[1], q[2]))
        q = own_pos(w)
        series["walker_own"].append((t, q))
        if q:
            out.write("%.2f,walker,own,%.3f,%.3f,%.3f\n" % (t, q[0], q[1], q[2]))
            pass
    time.sleep(2)
    rc = 0
    d = run_direction(series["walker_own"])
    print("run direction:", d, flush=True)
    if d is None:
        fails.append("walker did not run after settling")
        d = (1.0, 0.0)
    for tag in ("walker_own", "host_net", "host_pup", "obs_net", "obs_pup"):
        a = analyse(tag, series[tag], d[0], d[1])
        print(tag, a, flush=True)
        if a is None:
            fails.append("%s: too few samples" % tag)
        elif a["snaps"] is None:
            fails.append("%s: moved only %.1f m, the walker did not run" % (tag, a["moved"]))
        elif tag != "walker_own" and a["snaps"]:
            fails.append("%s: %d snapbacks, %.2f m backwards in total, largest %.2f m" % (tag, a["snaps"], a["back_total"], a["back_max"]))
    for g in games:
        if g.proc is None or g.proc.poll() is not None:
            fails.append("a client died")
    if fails:
        rc = 1
except BaseException as e:  # noqa: BLE001
    print("error:", type(e).__name__, e, flush=True)
    rc = 2
finally:
    out.close()
    for g in games:  # stop first so the logs are complete
        try:
            g.stop()
        except BaseException:  # noqa: BLE001
            pass
    stale = {}
    for i, g in enumerate(games):
        c = 0
        for lp in [g.log_path] + [os.path.join(dp, f) for dp, _, fs in os.walk(g.work) for f in fs if f.endswith(".log")]:
            try:
                with open(lp, errors="replace") as fh:
                    c = max(c, sum(1 for line in fh if "stale state applied" in line))
            except OSError:
                pass
        stale["c%d" % i] = c
    print("stale state packets applied per client:", stale, flush=True)
    if os.environ.get("SA_NET_TEST_REORDER") == "1" and sum(stale.values()):
        fails.append("stale State packets applied: %s" % stale)
        if rc == 0:
            rc = 1
print("PASS" if rc == 0 else "FAIL: " + "; ".join(fails), "run:", run, flush=True)
sys.exit(rc)
