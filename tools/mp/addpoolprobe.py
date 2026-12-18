#!/usr/bin/env python3
"""addpoolprobe.py: regression test for CPhysical::Add (0x0024BB00) unclamped sector loop.
Spawns a vehicle and moves it to an out-of-range coordinate (3e36, 3e36, 14) via SET_CAR_COORDINATES (00AB),
which calls CWorld::Add -> CPhysical::Add (0x0024BB00). Unpatched, x0=x1=0x7FFFFFFF wraps to -2^31 and
drains all 1200 entry info nodes (caller 0x0024bcc0), freezing the game thread for 8+ seconds.
Patched, sa_physguard intercepts CPhysical::Add, restores/skips the bad entity, and the game stays live."""
import os, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import paths  # noqa: E402
paths.no_portmap()
REPO = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 and not sys.argv[1].startswith("--") else paths.repo()
paths.gamectl(REPO)
from gamectl import HiddenGame  # noqa: E402

iso = paths.iso(REPO)
run = os.path.join(paths.runs(), time.strftime("%Y%m%d-%H%M%S") + "-addpoolprobe")
data = os.path.join(run, "data", "c0")
for sub in ("cache", "mc0", "mc1"):
    os.makedirs(os.path.join(data, sub), exist_ok=True)

g = HiddenGame(paths.exe(REPO), iso, data, paths.port(48510), keep=True, work=os.path.join(run, "c0"), kept_note=None, timeout=60.0)
fails = []
try:
    assert g.wait(900) and g.wait_player(900), "boot"
    g.skip_cutscenes(240)
    time.sleep(2)
    h = g.send("native 01F5 0 $", 10).split()[1].split("(")[0]
    g.send("native 00A1 %s 2495.0f -1686.0f 13.4f" % h, 10)
    time.sleep(2)
    # Spawn a Landstalker (400) near CJ so physguard records its sane position
    g.send("native 0247 400", 10)
    g.send("native 038B", 15)
    r = g.send("native 00A5 400 2490.0f -1680.0f 13.4f $", 10)
    veh = r.split()[1].split("(")[0]
    print("spawned veh handle:", veh, flush=True)
    time.sleep(1)
    pg_before = g.send("physguard", 10)
    print("physguard before:", pg_before, flush=True)

    # Trigger CPhysical::Add with extreme coordinate (3e36 -> 0x7FFFFFFF sector wrap)
    t0 = time.time()
    try:
        r2 = g.send("native 00AB %s 3e36f 3e36f 14.0f" % veh, 10)
        print("00AB reply (%.2fs):" % (time.time() - t0), r2, flush=True)
    except Exception as e:
        fails.append("00AB timed out / failed (%.2fs): %s" % (time.time() - t0, e))
        print("00AB FAILED:", e, flush=True)

    # Also test a second vehicle spawned directly at extreme coordinates (no prior sane position in g_good)
    if not fails:
        t1 = time.time()
        try:
            r3 = g.send("native 00A5 400 3e36f 3e36f 14.0f $", 10)
            print("00A5 extreme reply (%.2fs):" % (time.time() - t1), r3, flush=True)
        except Exception as e:
            fails.append("00A5 extreme timed out / failed (%.2fs): %s" % (time.time() - t1, e))
            print("00A5 extreme FAILED:", e, flush=True)

    if not fails:
        time.sleep(2)
        try:
            pg_after = g.send("physguard", 10)
            print("physguard after:", pg_after, flush=True)
            ctx = g.send("ctx", 10)
            print("ctx after:", ctx[:120], flush=True)
        except Exception as e:
            fails.append("game unresponsive after extreme add: %s" % e)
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

log_path = os.path.join(run, "c0", "game.log")
pool_lines = 0
freeze_lines = 0
if os.path.exists(log_path):
    with open(log_path, errors="replace") as fh:
        for line in fh:
            if "entry info nodes pool full" in line:
                pool_lines += 1
            if ("freeze report" in line.lower() or "game thread frozen" in line.lower()) and "[diag]" in line:
                freeze_lines += 1
print("log stats: entry_info_pool_full=%d diag_freeze=%d run=%s" % (pool_lines, freeze_lines, run), flush=True)
if pool_lines > 0:
    fails.append("entry info nodes pool full (%d lines)" % pool_lines)
if freeze_lines > 0:
    fails.append("freeze watchdog triggered (%d lines)" % freeze_lines)

if fails:
    print("FAIL:", "; ".join(fails), flush=True)
    sys.exit(1)
print("PASS", flush=True)
