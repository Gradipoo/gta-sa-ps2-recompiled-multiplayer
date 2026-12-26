#!/usr/bin/env python3
"""seatreuse.py: a player leaves and joins again into the same seat. 3 hidden games: host c0, mover c1, observer c2.
The mover joins, stays a while, does `net leave`, and joins again a couple of seconds later, so it takes the same
seat back before the observer's 10 s timeout forgets the old player. Its seq starts again from 1. If a receiver kept
the old player's last seq, the new player's states look old and are dropped: the puppet freezes.
Two rounds: SHORT (mover stayed ~4 s, old seq under 300) and LONG (stayed ~14 s, old seq over 300).
After each rejoin the mover is moved along the road by the probe, and the host and observer are checked:
  - the seat's states count grows (states are not dropped as stale)
  - their view of the seat (net status) and its puppet follow the mover (within FOLLOW m at the end)
  - no "stale state applied" lines in any log
DROPBYE=1 runs the same rounds with the mover's bye dropped (SA_NET_TEST_DROP_BYE=1), to check the host.
Exit 0 pass / 1 fail / 2 harness error."""
import math, os, re, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import paths  # noqa: E402
import netview  # noqa: E402  (tools/netview.py)
paths.no_portmap()
REPO = paths.repo()
paths.gamectl(REPO)
from gamectl import HiddenGame  # noqa: E402
iso = paths.iso(REPO)
PORT = paths.port(48440)
NET = paths.port(7798)
RX0, RY, RZ = 2239.4, -1261.9, 24.0
SPEED, MOVE_S = 6.0, 8.0
FOLLOW = 6.0
MIN_STATES = 30  # hidden games run ~20 fps, so ~8 s gives ~60 states; a frozen seat gets a handful at most

# DROPBYE=1: SA_NET_TEST_DROP_BYE=1, the mover's bye never reaches the host, so the host still holds the seat's old
# seq when the mover joins again (under 300 in both rounds). Checks the host side of the same seat reuse.
DROPBYE = os.environ.get("DROPBYE") == "1"
if DROPBYE:
    os.environ["SA_NET_TEST_DROP_BYE"] = "1"
run = os.path.join(paths.runs(), time.strftime("%Y%m%d-%H%M%S") + "-seatreuse" + ("-dropbye" if DROPBYE else ""))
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
    WH[g] = handle(g)  # the player ped is a new one after net leave / join, so never cache the handle
    for _ in range(5):  # the control reply is sometimes empty for a moment; retry before giving up
        r = g.send("native 00A0 %s $ $ $" % WH[g], 10) or ""
        v = re.findall(r"(-?\d+(?:\.\d+)?)", r.split(" ", 1)[1] if " " in r else "")
        if len(v) >= 3:
            return tuple(float(x) for x in v[:3])
        time.sleep(0.3)
    print("own_pos failed, last reply:", repr(r), flush=True)
    return None

def seat(g, pid):
    st = netview.status(g) or ""
    m = re.search(r"\| player %d active=(\d) puppet=(-?\d+) pos=(-?[\d.]+),(-?[\d.]+),(-?[\d.]+).*?states=(\d+)" % pid, st)
    if not m:
        return None
    return {"active": int(m.group(1)), "puppet": int(m.group(2)), "pos": tuple(float(m.group(k)) for k in (3, 4, 5)), "states": int(m.group(6))}

def pup_pos(g, idx):
    r = netview.puppets(g) or ""
    m = re.search(r"\| %d ped=\S+ pos=(-?[\d.]+),(-?[\d.]+),(-?[\d.]+)" % idx, r)
    return tuple(float(v) for v in m.groups()) if m else None

def find_id(host, mover):
    wp = own_pos(mover)
    st = netview.status(host) or ""
    for m in re.finditer(r"\| player (\d+) active=1 puppet=(-?\d+) pos=(-?[\d.]+),(-?[\d.]+)", st):
        if wp and math.hypot(float(m.group(3)) - wp[0], float(m.group(4)) - wp[1]) < 1.5 and int(m.group(1)) != 0:
            return int(m.group(1))
    return None

fails, games, rc = [], [], 2
try:
    host = mk(0); games.append(host); time.sleep(2)
    mv = mk(1); games.append(mv); time.sleep(2)
    ob = mk(2); games.append(ob)
    for g in games:
        assert g.wait(900) and g.wait_player(900), "boot"
        g.skip_cutscenes(240)
    time.sleep(3)
    for i, g in enumerate(games):
        g.send("native 00A1 %s %.2ff %.2ff 13.4f" % (handle(g), 2495.0 + 2 * i, -1682.0), 10)
    time.sleep(3)
    print("host:", host.send("net host %d %s" % (NET, netview.CODE), 20), flush=True); time.sleep(3)
    print("mover join:", mv.send("net join 127.0.0.1:%d %s" % (NET, netview.CODE), 20), flush=True); time.sleep(3)
    print("observer join:", ob.send("net join 127.0.0.1:%d %s" % (NET, netview.CODE), 20), flush=True); time.sleep(12)
    print("drop bye:", DROPBYE, flush=True)
    rc = 0
    mh = handle(mv)
    for tag, stay in (("SHORT", 4.0), ("LONG", 14.0)):
        # put the mover on the road, let it stay `stay` seconds so its seq grows
        mv.send("native 00A1 %s %.2ff %.2ff %.2ff" % (mh, RX0, RY, RZ), 10)
        time.sleep(stay)
        pid_before = find_id(host, mv)
        print(tag, "seat before leave:", pid_before, "host:", seat(host, pid_before) if pid_before else None, flush=True)
        print(tag, "leave:", mv.send("net leave", 20), flush=True)
        time.sleep(2)
        print(tag, "rejoin:", mv.send("net join 127.0.0.1:%d %s" % (NET, netview.CODE), 20), flush=True)
        time.sleep(4)
        mv.send("native 00A1 %s %.2ff %.2ff %.2ff" % (mh, RX0, RY, RZ), 10)
        time.sleep(2)
        pid = find_id(host, mv)
        if DROPBYE and pid is not None:
            # with the bye lost the host keeps the old seat active and gives the rejoining mover a new seat, so the old
            # puppet stands where the mover is for up to the 10 s timeout. The live seat is the matching one whose
            # states count is lowest (it started again from 0).
            wp = own_pos(mv)
            cands = []
            for m in re.finditer(r"\| player (\d+) active=1 puppet=(-?\d+) pos=(-?[\d.]+),(-?[\d.]+)", netview.status(host) or ""):
                i = int(m.group(1))
                if i != 0 and wp and math.hypot(float(m.group(3)) - wp[0], float(m.group(4)) - wp[1]) < 1.5:
                    s = seat(host, i)
                    if s:
                        cands.append((s["states"], i))
            if cands:
                pid = min(cands)[1]
        print(tag, "seat after rejoin:", pid, flush=True)
        print(tag, "host status after rejoin:", netview.status(host), flush=True)
        print(tag, "obs status after rejoin:", netview.status(ob), flush=True)
        if pid is None:
            fails.append("%s: host does not see the mover after rejoin" % tag)
            continue
        if pid_before is not None and pid != pid_before and not DROPBYE:
            fails.append("%s: mover came back in seat %d, not %d" % (tag, pid, pid_before))
        before = {n: seat(g, pid) for n, g in (("host", host), ("obs", ob))}
        start = own_pos(mv)
        x, last, t0 = RX0, time.time(), time.time()
        while time.time() - t0 < MOVE_S:
            now = time.time(); x += SPEED * (now - last); last = now
            mv.send("native 00A1 %s %.3ff %.3ff %.3ff" % (mh, x, RY, RZ), 10)
            time.sleep(0.1)
        time.sleep(1.5)
        end = own_pos(mv)
        moved = math.dist(start[:2], end[:2]) if start and end else 0.0
        print(tag, "mover moved %.1f m" % moved, "from", start, "to", end, flush=True)
        if moved < 20:
            fails.append("%s: mover only moved %.1f m" % (tag, moved))
        for n, g in (("host", host), ("obs", ob)):
            s = seat(g, pid)
            b = before[n]
            if not s or not s["active"]:
                fails.append("%s: %s does not list seat %d as active" % (tag, n, pid))
                continue
            grew = s["states"] - (b["states"] if b else 0)
            dnet = math.dist(s["pos"][:2], end[:2]) if end else 99
            pp = pup_pos(g, s["puppet"]) if s["puppet"] >= 0 else None
            dpup = math.dist(pp[:2], end[:2]) if pp and end else 99
            print(tag, n, "states grew", grew, "net off by %.1f m" % dnet, "puppet", pp, "off by %.1f m" % dpup, flush=True)
            if grew < MIN_STATES:
                fails.append("%s: %s seat %d states grew only %d (stale drops?)" % (tag, n, pid, grew))
            if dnet > FOLLOW:
                fails.append("%s: %s view of seat %d is %.1f m from the mover" % (tag, n, pid, dnet))
            if dpup > FOLLOW:
                fails.append("%s: %s puppet of seat %d is %.1f m from the mover (frozen?)" % (tag, n, pid, dpup))
    for g in games:
        if g.proc is None or g.proc.poll() is not None:
            fails.append("a client died")
except BaseException as e:  # noqa: BLE001
    print("error:", type(e).__name__, e, flush=True)
    rc = 2
finally:
    for g in games:
        try:
            g.stop()
        except BaseException:  # noqa: BLE001
            pass
    stale = {}
    for i in range(3):
        c = 0
        w = os.path.join(run, "c%d" % i)
        for dp, _, fs in os.walk(w):
            for f in fs:
                if f.endswith(".log"):
                    try:
                        c += sum(1 for line in open(os.path.join(dp, f), errors="replace") if "stale state applied" in line)
                    except OSError:
                        pass
        stale["c%d" % i] = c
    print("stale state lines per client:", stale, flush=True)
    if sum(stale.values()):
        fails.append("stale state lines: %s" % stale)
if rc == 0 and fails:
    rc = 1
print("PASS" if rc == 0 else "FAIL: " + "; ".join(fails), "run:", run, flush=True)
sys.exit(rc)
