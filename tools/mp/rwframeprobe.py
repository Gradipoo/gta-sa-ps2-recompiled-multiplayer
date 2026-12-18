#!/usr/bin/env python3
"""rwframeprobe.py: regression test for RenderWare's RwFrameForAllObjects (0x0033F018) spinning for ever on a bad RwFrame.
CAutomobile's door update (fn_00144F00, return 0x144FE8) passes m_aCarNodes[door] (vehicle +0x688 + 4*node) to
RwFrameForAllObjects without checking it. Spawns a Landstalker (400), warps CJ in, points door node 10 at 0x10 (not a
frame, as on the vehicle corrupted at (0,0,0) in 20261217-231946-chaos) and opens the doors (OPEN_CAR_DOOR 0657).
Unpatched: the sentinel 0x10+0x90 never comes back and the game thread spins at pc 0x33F050 (freeze watchdog fires).
Patched: sa_limits' frameForAllHook logs "[sa-list] RWFRAME" and returns the frame; the game stays live."""
import os, sys, time, struct
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import paths  # noqa: E402
paths.no_portmap()
REPO = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 and not sys.argv[1].startswith("--") else paths.repo()
paths.gamectl(REPO)
from gamectl import HiddenGame  # noqa: E402

iso = paths.iso(REPO)
run = os.path.join(paths.runs(), time.strftime("%Y%m%d-%H%M%S") + "-rwframeprobe")
data = os.path.join(run, "data", "c0")
for sub in ("cache", "mc0", "mc1"):
    os.makedirs(os.path.join(data, sub), exist_ok=True)

def words(g, addr, n):
    r = g.send("peek 0x%x %d" % (addr, 4 * n), 10).split()
    return list(struct.unpack("<%dI" % n, bytes.fromhex(r[1])[:4 * n]))

def poke32(g, addr, val):
    return g.send("poke 0x%x %s" % (addr, struct.pack("<I", val).hex()), 10)

DOOR_NODE = 10
BAD_FRAME = 0x10
g = HiddenGame(paths.exe(REPO), iso, data, paths.port(48533), keep=True, work=os.path.join(run, "c0"), kept_note=None, timeout=60.0)
fails = []
try:
    assert g.wait(900) and g.wait_player(900), "boot"
    g.skip_cutscenes(240)
    time.sleep(2)
    h = g.send("native 01F5 0 $", 10).split()[1].split("(")[0]
    g.send("native 00A1 %s 2495.0f -1686.0f 13.4f" % h, 10)
    time.sleep(2)
    g.send("native 0247 400", 10)
    g.send("native 038B", 15)
    veh = int(g.send("native 00A5 400 2490.0f -1680.0f 13.4f $", 10).split()[1].split("(")[0])
    time.sleep(1)
    pool = words(g, 0x66B91C, 1)[0]
    objs = words(g, pool, 1)[0]
    v = objs + (veh >> 8) * 0xA80
    node_addr = v + 0x688 + 4 * DOOR_NODE
    print("veh %08x door node %d at %08x = %08x" % (v, DOOR_NODE, node_addr, words(g, node_addr, 1)[0]), flush=True)
    g.send("native 036A %s %d" % (h, veh), 10)
    time.sleep(2)
    # baseline: doors work on the intact car and the game is live
    t0 = time.time()
    g.send("native 01F5 0 $", 5)
    print("baseline game-thread reply %.2fs" % (time.time() - t0), flush=True)

    print("poke door node -> 0x%x:" % BAD_FRAME, poke32(g, node_addr, BAD_FRAME), "now %08x" % words(g, node_addr, 1)[0], flush=True)
    for d in (2, 3, 4, 5, 0, 1):
        try:
            print("open door", d, g.send("native 0657 %d %d" % (veh, d), 6), flush=True)
        except Exception as e:
            print("open door" % (), d, "no reply:", e, flush=True)
    live = 0
    for k in range(12):
        time.sleep(1)
        try:
            t = time.time()
            rep = g.send("native 01F5 0 $", 4)
            if not rep.strip().startswith("ok"):
                raise RuntimeError(rep.strip()[:80])
            live += 1
            print("t+%d game thread answered in %.2fs" % (k + 1, time.time() - t), flush=True)
        except Exception as e:
            print("t+%d game thread did not answer: %s" % (k + 1, e), flush=True)
    if live < 12:
        fails.append("game thread stopped answering after the bad door node (%d/12 replies)" % live)
finally:
    try:
        g.stop()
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

time.sleep(1)
freeze_33f = 0
freeze_any = 0
rwframe_logs = 0
log_path = os.path.join(run, "c0", "game.log")
if os.path.exists(log_path):
    with open(log_path, errors="replace") as fh:
        for line in fh:
            if "[diag] game thread stopped" in line:
                freeze_any += 1
                if "pc=0x0033f0" in line:
                    freeze_33f += 1
            if "[sa-list] RWFRAME" in line:
                rwframe_logs += 1
print("log stats: freeze_0x33f050=%d diag_freeze=%d rwframe_guard_logs=%d run=%s" % (freeze_33f, freeze_any, rwframe_logs, run), flush=True)
if freeze_any > 0:
    fails.append("freeze watchdog triggered (%d, of which pc 0x33f0xx: %d)" % (freeze_any, freeze_33f))
if fails:
    print("FAIL:", "; ".join(fails), flush=True)
    sys.exit(1)
print("PASS", flush=True)

