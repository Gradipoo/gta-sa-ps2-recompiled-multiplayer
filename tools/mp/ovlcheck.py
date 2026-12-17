#!/usr/bin/env python3
"""ovlcheck.py: single-instance check that host-side clothes rebuilds keep the game's resident overlay.
Boots one hidden game, records the resident overlay, runs puppet self / puppet spawn (both rebuild clothes via
CClothes::RebuildPlayer, which loads clothes.nm into the shared overlay region), then reads the overlay again.
PASS = the overlay the game had resident before is resident after. An empty overlay name fails: the check could not see which overlay was resident. Exit 0 pass / 1 fail / 2 error."""
import os, re, sys, time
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
def parse_overlay(reply):
    """The resident overlay name from a `hotreload overlay` reply ("overlay NAME first words HHHHHHHH HHHHHHHH"),
    plus the two first words. "" for the name when the reply has no name or is not that reply."""
    m = re.match(r"^(?:ok )?overlay\s*(.*?)\s*first words\s+([0-9a-fA-F]{8})\s+([0-9a-fA-F]{8})\s*$", (reply or "").strip())
    if not m:
        return "", ""
    return m.group(1).strip(), m.group(2).lower() + " " + m.group(3).lower()

def ovl(g):
    reply = g.send("hotreload overlay")
    name, words = parse_overlay(reply)
    return name, words, (reply or "").strip()

def label(o):
    return "%s [%s]" % (o[0] or "<empty>", o[1] or "?")
rc = 2
g = HiddenGame(paths.exe(REPO), iso, data, paths.port(47900), keep=True, work=os.path.join(run, "c0"), kept_note=None, timeout=60.0)
try:
    assert g.wait(900) and g.wait_player(900), "boot failed"
    g.skip_cutscenes(240)
    time.sleep(5)
    before = ovl(g)
    print("before:", label(before), "reply:", repr(before[2]), flush=True)
    steps = []
    for cmd in ("puppet self buff", "puppet spawn"):
        r = g.send(cmd)
        time.sleep(3)
        steps.append((cmd, r.strip()[:80], ovl(g)))
        print(cmd, "->", steps[-1][1], "| overlay:", label(steps[-1][2]), "reply:", repr(steps[-1][2][2]), flush=True)
    t = [g.send("trainer ticks") for _ in range(1)]
    time.sleep(2)
    t.append(g.send("trainer ticks"))
    print("ticks:", [x.strip()[:60] for x in t], flush=True)
    # the overlay is identified by its name; an empty name means the check cannot see what is resident, so it fails
    fails = []
    if not before[0]:
        fails.append("no resident overlay reported before the rebuilds (reply %r)" % before[2])
    for cmd, _, o in steps:
        if not o[0]:
            fails.append("no resident overlay reported after %s (reply %r)" % (cmd, o[2]))
        elif o[0] != before[0]:
            fails.append("resident overlay changed after %s: %s, was %s" % (cmd, label(o), label(before)))
    rc = 1 if fails else 0
    print("PASS" if rc == 0 else "FAIL: " + "; ".join(fails), flush=True)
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
