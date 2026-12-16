#!/usr/bin/env python3
"""ovlcheck.py: single-instance check that host-side clothes rebuilds keep the game's resident overlay.
Boots one hidden game, records the resident overlay, runs puppet self / puppet spawn (both rebuild clothes via
CClothes::RebuildPlayer, which loads clothes.nm into the shared overlay region), then reads the overlay again.
PASS = the overlay the game had resident before is resident after. Exit 0 pass / 1 fail / 2 error."""
import os, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import paths  # noqa: E402  (tools/mp/paths.py: repo, exe, iso, runs, ports)
paths.no_portmap()
REPO = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 and not sys.argv[1].startswith("--") else paths.repo()
paths.gamectl(REPO)
from gamectl import HiddenGame  # noqa: E402
iso = paths.iso(REPO)
run = os.path.join(paths.runs(), time.strftime("%Y%m%d-%H%M%S") + "-ovl")
data = os.path.join(run, "data")
for sub in ("cache", "mc0", "mc1"):
    os.makedirs(os.path.join(data, sub))
def ovl(g):
    return g.send("hotreload overlay").split(" first words")[0]
rc = 2
g = HiddenGame(paths.exe(REPO), iso, data, paths.port(47900), keep=True, work=os.path.join(run, "c0"), kept_note=None, timeout=60.0)
try:
    assert g.wait(900) and g.wait_player(900), "boot failed"
    g.skip_cutscenes(240)
    time.sleep(5)
    before = ovl(g)
    print("before:", before, flush=True)
    steps = []
    for cmd in ("puppet self buff", "puppet spawn"):
        r = g.send(cmd)
        time.sleep(3)
        steps.append((cmd, r.strip()[:80], ovl(g)))
        print(cmd, "->", steps[-1][1], "| overlay:", steps[-1][2], flush=True)
    t = [g.send("trainer ticks") for _ in range(1)]
    time.sleep(2)
    t.append(g.send("trainer ticks"))
    print("ticks:", [x.strip()[:60] for x in t], flush=True)
    rc = 0 if all(s[2] == before for s in steps) else 1
    print("PASS" if rc == 0 else "FAIL: resident overlay changed from %r" % before, flush=True)
except Exception as e:  # noqa: BLE001
    print("error:", type(e).__name__, e, flush=True)
finally:
    try:
        g.stop()
    except Exception:  # noqa: BLE001
        pass
    try:
        g.close()
    except Exception:  # noqa: BLE001
        pass
sys.exit(rc)
