#!/usr/bin/env python3
"""delcarprobe.py: regression test for CVehicle::~CVehicle -> CPed::FlagToDestroyWhenNextProcessed (0x0019D2C0)
destroying a live puppet when its vehicle is deleted, causing 0x461d10 JALR-to-0 crash and puppet flipping to by=1 at (0,0,0).
Host spawns a car via CREATE_CAR (00A5) and drives it; joiner rides along as passenger (so host's puppet of joiner
sits in host's car_h); host warps out of car_h and deletes car_h via DELETE_CAR (00A6).
Unpatched: CVehicle::~CVehicle calls FlagToDestroyWhenNextProcessed (0x0019D2C0) on the puppet, setting bRemoveFromWorld;
the game deletes the puppet and crashes with JALR-to-0 at 0x461d10 (or puppet flips to by=1 / 0,0,0).
Patched: puppet is cleanly unseated, keeps by=2 and valid position, and stays live with no crash."""
import os, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import paths  # noqa: E402
import netview  # noqa: E402  (tools/netview.py)
paths.no_portmap()
REPO = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 and not sys.argv[1].startswith("--") else paths.repo()
paths.gamectl(REPO)
from gamectl import HiddenGame  # noqa: E402

iso = paths.iso(REPO)
run = os.path.join(paths.runs(), time.strftime("%Y%m%d-%H%M%S") + "-delcarprobe")

def mk(i):
    data = os.path.join(run, "data", "c%d" % i)
    for sub in ("cache", "mc0", "mc1"):
        os.makedirs(os.path.join(data, sub), exist_ok=True)
    return HiddenGame(paths.exe(REPO), iso, data, paths.port(48520) + i, keep=True, work=os.path.join(run, "c%d" % i), kept_note=None, timeout=60.0)

def parse_puppet(line, idx=0):
    parts = line.split(" | ")
    if idx + 1 >= len(parts):
        return None
    seg = parts[idx + 1]
    d = {}
    for tok in seg.split():
        if "=" in tok:
            k, v = tok.split("=", 1)
            d[k] = v
    return d

def handle(g):
    return g.send("native 01F5 0 $", 10).split()[1].split("(")[0]

def tp(g, x, y, z):
    g.send("native 00A1 %s %.2ff %.2ff %.2ff" % (handle(g), x, y, z), 10)

games = []
fails = []
try:
    host = mk(0); games.append(host); time.sleep(2)
    j = mk(1); games.append(j)
    for g in games:
        assert g.wait(900) and g.wait_player(900), "boot"
        g.skip_cutscenes(240)
    time.sleep(2)
    tp(host, 2495.0, -1686.0, 13.4)
    tp(j, 2495.0, -1680.0, 13.4)
    time.sleep(2)

    print("host:", host.send("net host %d %s" % (paths.port(7815), netview.CODE), 20), flush=True)
    time.sleep(2)
    print("join:", j.send("net join 127.0.0.1:%d %s" % (paths.port(7815), netview.CODE), 20), flush=True)
    time.sleep(6)

    # Host spawns a Landstalker (400) via CREATE_CAR (00A5) and warps into it as driver
    host.send("native 0247 400", 10)
    host.send("native 038B", 15)
    car_h = host.send("native 00A5 400 2495.0f -1678.0f 13.4f $", 10).split()[1].split("(")[0]
    host.send("native 036A %s %s" % (handle(host), car_h), 10)
    print("host driving car_h:", car_h, flush=True)

    # Wait for joiner's puppet of host to board its copy of the car
    jp_in = None
    for _ in range(25):
        p = parse_puppet(netview.puppets(j, 10), 0)
        if p and p.get("veh", "00000000") != "00000000":
            jp_in = p
            break
        time.sleep(0.5)
    assert jp_in, "joiner puppet of host never boarded car"
    cx, cy, cz = [float(v) for v in jp_in["carpos"].split(",")]
    tp(j, cx + 2.5, cy, cz)
    time.sleep(1.0)

    # Joiner presses triangle -> rideAlong warps joiner in as passenger -> host's puppet of joiner boards host's car_h!
    j.send("padhold 1000", 5); time.sleep(0.4); j.send("padhold 0", 5)
    hp_in = None
    for _ in range(25):
        p = parse_puppet(netview.puppets(host, 10), 0)
        if p and p.get("veh", "00000000") != "00000000":
            hp_in = p
            break
        time.sleep(0.5)
    print("host puppet of joiner in car_h:", hp_in, flush=True)
    assert hp_in and hp_in.get("veh") != "00000000", "host puppet of joiner never boarded car_h"

    # Host warps CJ out of car_h, then deletes car_h out from under host's puppet of joiner!
    host.send("native 0362 %s 2490.0f -1686.0f 13.4f" % handle(host), 10)
    time.sleep(0.5)
    print("DELETE_CAR:", host.send("native 00A6 %s" % car_h, 10), flush=True)
    time.sleep(3.5)

    try:
        L1 = netview.puppets(host, 10)
        p1 = parse_puppet(L1, 0)
        print("host puppet +3.5s after DELETE_CAR:", p1, flush=True)
        proc1 = int(p1["processed"])
        time.sleep(1.5)
        L2 = netview.puppets(host, 10)
        p2 = parse_puppet(L2, 0)
        proc2 = int(p2["processed"])
        print("host puppet +5.0s after DELETE_CAR:", p2, flush=True)
        if p1.get("by") != "2" or p2.get("by") != "2":
            fails.append("DELETE_CAR flipped by=%s/%s (want 2)" % (p1.get("by"), p2.get("by")))
        if p1.get("pos") == "0.00,0.00,0.00" or p2.get("pos") == "0.00,0.00,0.00":
            fails.append("DELETE_CAR left puppet at (0,0,0)")
        if (int(p1.get("eflags", "0"), 16) & 0x00000800) != 0 or (int(p2.get("eflags", "0"), 16) & 0x00000800) != 0:
            fails.append("DELETE_CAR set bRemoveFromWorld (eflags=%s/%s)" % (p1.get("eflags"), p2.get("eflags")))
        if proc2 <= proc1:
            fails.append("DELETE_CAR stopped puppet processing (%d -> %d)" % (proc1, proc2))
    except Exception as e:
        fails.append("host crashed/unresponsive after DELETE_CAR: %s" % e)
finally:
    for g in games:
        for f in (lambda: g.send("net leave", 5), g.stop):
            try:
                f()
            except Exception:
                pass
        try:
            if g.proc and g.proc.poll() is None:
                g.proc.kill()
                g.proc.wait(timeout=5)
        except Exception:
            pass
        try:
            g.close()
        except Exception:
            pass

log_path = os.path.join(run, "c0", "game.log")
faults = 0
fault_lines = []
if os.path.exists(log_path):
    with open(log_path, errors="replace") as fh:
        for line in fh:
            if "guest-branch:missing-target" in line or "guest fault report" in line:
                faults += 1
                if len(fault_lines) < 3:
                    fault_lines.append(line.strip()[:200])
print("log stats: guest_faults=%d run=%s" % (faults, run), flush=True)
for fl in fault_lines:
    print("  FAULT:", fl, flush=True)
if faults > 0:
    fails.append("guest fault in host log (%d)" % faults)

if fails:
    print("FAIL:", "; ".join(fails), flush=True)
    sys.exit(1)
print("PASS", flush=True)
