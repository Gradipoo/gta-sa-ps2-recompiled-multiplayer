#!/usr/bin/env python3
"""lookdrain.py [REPO]: targeted check of the freeze A fix with 2 hidden games. The host boots and hosts; the joiner joins
while its intro cutscene still has cutscene.nm loaded, so the looks it gets (its own character, the host's puppet) must be
held back; then its cutscenes are skipped and the held-back looks must be posted again and applied, with the game running.
Exit 0 pass / 1 fail / 2 error."""
import os, re, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import paths  # noqa: E402  (tools/mp/paths.py: repo, exe, iso, runs, ports)
import netview  # noqa: E402  (tools/netview.py)
paths.no_portmap()
REPO = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 and not sys.argv[1].startswith("--") else paths.repo()
paths.gamectl(REPO)
from gamectl import HiddenGame  # noqa: E402
iso = paths.iso(REPO)
run = os.path.join(paths.runs(), time.strftime("%Y%m%d-%H%M%S") + "-lookdrain")
def mk(i):
    data = os.path.join(run, "data", "c%d" % i)
    for sub in ("cache", "mc0", "mc1"):
        os.makedirs(os.path.join(data, sub))
    return HiddenGame(paths.exe(REPO), iso, data, paths.port(47960) + i, keep=True, work=os.path.join(run, "c%d" % i), kept_note=None, timeout=60.0)
def ovl(g):
    return (g.send("hotreload overlay", 10) or "").split(" first words")[0].replace("overlay", "").strip()
def text(g):
    with open(g.log_path, errors="replace") as fh:
        return fh.read()
def ticks(g):
    m = re.match(r"ok (\d+)", g.send("trainer ticks", 10) or "")
    return int(m.group(1)) if m else None
rc, fails, games = 2, [], []
try:
    host = mk(0); games.append(host)
    time.sleep(2)
    joiner = mk(1); games.append(joiner)
    assert host.wait(900) and host.wait_player(900), "host boot"
    host.skip_cutscenes(240)
    time.sleep(3)
    print("host:", host.send("net host %d %s" % (paths.port(7780), netview.CODE), 20), flush=True)
    assert joiner.wait(900), "joiner boot"
    t0 = time.time()
    while ovl(joiner) != "cutscene.nm" and time.time() - t0 < 600:
        time.sleep(1)
    print("joiner overlay:", repr(ovl(joiner)), flush=True)
    if ovl(joiner) != "cutscene.nm":
        raise RuntimeError("the joiner never had cutscene.nm loaded")
    print("join:", joiner.send("net join 127.0.0.1:%d %s" % (paths.port(7780), netview.CODE), 20), flush=True)
    t0 = time.time()
    while "held back while cutscene.nm" not in text(joiner) and time.time() - t0 < 60:
        time.sleep(1)
    time.sleep(5)
    held = text(joiner).count("held back while cutscene.nm")
    print("held back:", held, "overlay:", repr(ovl(joiner)), flush=True)
    if not held:
        fails.append("nothing was held back while the joiner's cutscene had cutscene.nm loaded")
    joiner.wait_player(300)
    joiner.skip_cutscenes(300)
    t0 = time.time()
    while "held-back look(s) posted again" not in text(joiner) and time.time() - t0 < 120:
        time.sleep(1)
    time.sleep(5)
    t = text(joiner)
    print("posted again:", t.count("held-back look(s) posted again"), "puppets:", (netview.puppets(joiner) or "")[:60], flush=True)
    if "held-back look(s) posted again" not in t:
        fails.append("the held-back looks were never posted again")
    time.sleep(10)  # puppet hp=0 regression (12/15): a puppet that fell with no collision died on the first ground after the cutscene
    for g, name in ((host, "host"), (joiner, "joiner")):
        hps = re.findall(r"hp=(-?[\d.]+)", netview.puppets(g) or "")
        print(name, "sees puppet hp:", hps, flush=True)
        if not hps or any(float(h) <= 0 for h in hps):
            fails.append("%s sees a dead puppet (hp %s) while its player is alive" % (name, hps))
    a = ticks(joiner); time.sleep(2); b = ticks(joiner)
    print("joiner ticks:", a, "->", b, flush=True)
    if a is None or b is None or b <= a:
        fails.append("joiner game frames not advancing")
    for g, name in ((host, "host"), (joiner, "joiner")):
        tx = text(g)
        for bad in ("missing-target", "thread 1 -> dormant"):
            if bad in tx:
                fails.append("%s log has %s" % (name, bad))
    rc = 1 if fails else 0
    print("PASS" if rc == 0 else "FAIL: " + "; ".join(fails), "run:", run, flush=True)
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
