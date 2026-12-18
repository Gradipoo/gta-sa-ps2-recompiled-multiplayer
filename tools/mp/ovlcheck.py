#!/usr/bin/env python3
"""ovlcheck.py: single-instance check that each clothes rebuild the probe triggers loads CLOTHES.NM and unloads it again.
Boots one hidden game, then triggers two clothes rebuilds: `puppet self buff` (the local CJ's look) and
`puppet clothes 0 2 ...` (a spawned puppet's clothes). Both call CClothes::RebuildPlayer, which loads clothes.nm into
the shared overlay region and unloads it after. `puppet spawn` alone does not rebuild (measured: no clothes.nm load).
The game logs overlay loads ("[sa-overlay] load NAME") but not unloads, so the unload is read from `hotreload overlay`
after the rebuild: its name is "" when no overlay is loaded. Between rebuilds "" is the normal state.
PASS = for each trigger: the reply is not an error, the log gained a clothes.nm load before the reply, no other overlay
was loaded in that window, the rebuild finished within the timeout, and the overlay reply afterwards is a valid reply
with an empty name. FAIL = a missing load, a wrong overlay name, an error reply, or a timeout. Exit 0 pass / 1 fail / 2 error.
Self-test switches (each must make the check FAIL):
  --drop-trigger NAME   do not send the trigger whose command starts with NAME (expects a missing load)
  --expect-overlay NAME look for NAME instead of clothes.nm in the log (a made-up name expects a missing load)"""
import os, re, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import paths  # noqa: E402  (tools/mp/paths.py: repo, exe, iso, runs, ports)
paths.no_portmap()
ARGS = sys.argv[1:]
def opt(flag, default=None):
    return ARGS[ARGS.index(flag) + 1] if flag in ARGS and ARGS.index(flag) + 1 < len(ARGS) else default
DROP = opt("--drop-trigger")
EXPECT = opt("--expect-overlay", "clothes.nm").lower()
positional = [a for i, a in enumerate(ARGS) if not a.startswith("--") and (i == 0 or ARGS[i - 1] not in ("--drop-trigger", "--expect-overlay"))]
REPO = os.path.abspath(positional[0]) if positional else paths.repo()
paths.gamectl(REPO)
from gamectl import HiddenGame  # noqa: E402
TIMEOUT = 20.0  # seconds for one trigger's reply and its log lines
TRIGGERS = ("puppet self buff", "puppet clothes 0 2 worktr jeansdenim")
LOAD_RE = re.compile(r"\[sa-overlay\] load (\S+)")
OVERLAY_RE = re.compile(r"^(?:ok )?overlay\s*(.*?)\s*first words\s+([0-9a-fA-F]{8})\s+([0-9a-fA-F]{8})\s*$")

def parse_overlay(reply):
    """(valid, name) from a `hotreload overlay` reply ("overlay NAME first words HHHHHHHH HHHHHHHH").
    valid is False for an error or any other reply; name is "" when no overlay is loaded."""
    m = OVERLAY_RE.match((reply or "").strip())
    if not m:
        return False, ""
    return True, m.group(1).strip().lower()

def is_error(reply):
    s = (reply or "").strip().lower()
    return not s or s.startswith("error") or s.startswith("err ") or "timeout" in s

def log_lines(g):
    with open(g.log_path, errors="replace") as fh:
        return fh.read().splitlines()

def loads_since(g, start):
    return [m.group(1).lower() for l in log_lines(g)[start:] for m in [LOAD_RE.search(l)] if m]

iso = paths.iso(REPO)
run = os.path.join(paths.runs(), time.strftime("%Y%m%d-%H%M%S") + "-ovl")
data = os.path.join(run, "data")
for sub in ("cache", "mc0", "mc1"):
    os.makedirs(os.path.join(data, sub))
print("exe:", paths.exe(REPO), "| expect overlay:", EXPECT, "| drop trigger:", DROP or "none", flush=True)
rc = 2
g = HiddenGame(paths.exe(REPO), iso, data, paths.port(47900), keep=True, work=os.path.join(run, "c0"), kept_note=None, timeout=100.0)
try:
    assert g.wait(900) and g.wait_player(900), "boot failed"
    g.skip_cutscenes(240)
    time.sleep(5)
    fails = []
    spawned = False
    for cmd in TRIGGERS:
        if cmd.startswith("puppet clothes") and not spawned:
            r = g.send("puppet spawn", TIMEOUT)
            spawned = True
            print("puppet spawn ->", (r or "").strip()[:80], flush=True)
            if is_error(r):
                fails.append("puppet spawn failed (reply %r)" % (r or "").strip())
            time.sleep(2)
        start = len(log_lines(g))
        if DROP and cmd.startswith(DROP):
            print("trigger dropped:", cmd, flush=True)
            reply = "(dropped)"
        else:
            t0 = time.time()
            try:
                reply = g.send(cmd, TIMEOUT)
            except OSError as e:
                reply = "timeout: %s" % e
            took = time.time() - t0
        # the load is logged while the rebuild runs; give the log a moment to be written
        deadline = time.time() + 3.0
        while time.time() < deadline and EXPECT not in loads_since(g, start):
            time.sleep(0.25)
        loads = loads_since(g, start)
        oreply = (g.send("hotreload overlay", TIMEOUT) or "").strip()
        valid, name = parse_overlay(oreply)
        print("%s -> %s | overlay loads in window: %s | after: %r" % (cmd, (reply or "").strip()[:80], loads or "none", oreply), flush=True)
        if not (DROP and cmd.startswith(DROP)):
            if is_error(reply):
                fails.append("%s: error or timeout (reply %r)" % (cmd, (reply or "").strip()))
            elif took > TIMEOUT:
                fails.append("%s: timeout (%.1f s)" % (cmd, took))
        if EXPECT not in loads:
            fails.append("%s: missing %s load (loads in window: %s)" % (cmd, EXPECT, ", ".join(loads) or "none"))
        wrong = [l for l in loads if l != EXPECT]
        if wrong:
            fails.append("%s: wrong overlay name loaded: %s (expected %s)" % (cmd, ", ".join(wrong), EXPECT))
        if not valid:
            fails.append("%s: hotreload overlay reply is an error or not an overlay reply (%r)" % (cmd, oreply))
        elif name:
            fails.append("%s: overlay %s still loaded after the rebuild (expected it unloaded)" % (cmd, name))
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
