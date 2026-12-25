#!/usr/bin/env python3
"""farprobe.py [REPO]  (env FAR_EXE: another build of the game; FAR_PORT: control port base, default 47990; FAR_NET: net port, default 7790): adversarial checks for the puppet fall fix (no cutscene involved).
host + joiner at Grove St. 1) joiner goes ~1 km away (no collision near its puppet on the host), 40 s, comes back:
host's puppet of the joiner must be alive and at the joiner's height. 2) joiner dropped from 25 m: the puppet must come
down with it (not hang in the air). 3) joiner on a roof-height spot then back down. Health sync: after a settle, the host's
puppet of the joiner must show the joiner's real health (within HP_TOL): after the drop, after a set to 37, and after the joiner
dies (puppet dead too) and respawns (puppet alive again, full health). Exit 0 pass / 1 fail / 2 error."""
import math, os, re, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import paths  # noqa: E402  (tools/mp/paths.py: repo, exe, iso, runs, ports)
import netview  # noqa: E402  (tools/netview.py)
paths.no_portmap()
REPO = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 and not sys.argv[1].startswith("--") else paths.repo()
paths.gamectl(REPO)
from gamectl import HiddenGame  # noqa: E402
iso = paths.iso(REPO)
EXE = os.environ.get("FAR_EXE") or paths.exe(REPO)
PORT = paths.port(os.environ.get("FAR_PORT", "47990"))
NET = paths.port(os.environ.get("FAR_NET", "7790"))
HP_TOL = 2.0
run = os.path.join(paths.runs(), time.strftime("%Y%m%d-%H%M%S") + "-far")
def mk(i):
    data = os.path.join(run, "data", "c%d" % i)
    for sub in ("cache", "mc0", "mc1"):
        os.makedirs(os.path.join(data, sub))
    return HiddenGame(EXE, iso, data, PORT + i, keep=True, work=os.path.join(run, "c%d" % i), kept_note=None, timeout=60.0)
def handle(g):
    return g.send("native 01F5 0 $", 10).split()[1].split("(")[0]
def tp(g, x, y, z):
    g.send("native 00A1 %s %.2ff %.2ff %.2ff" % (handle(g), x, y, z), 10)
def own(g):
    h = handle(g)
    r = g.send("native 00A0 %s $ $ $" % h, 10) or ""
    hp = g.send("native 0226 %s $" % h, 10) or ""
    return r.strip()[:80], hp.strip()[:20]
def pup(g):
    r = netview.puppets(g) or ""
    m = re.search(r"pos=(-?[\d.]+),(-?[\d.]+),(-?[\d.]+) hp=(-?[\d.]+)", r)
    s = re.search(r"sinks=(\d+)", r)
    st = re.search(r" state=(\d+)", r)
    global last_state
    last_state = int(st.group(1)) if st else None
    return (tuple(float(v) for v in m.groups()) if m else None), (s.group(1) if s else None)
last_state = None
fails, games, rc = [], [], 2
def own_hp(o):
    m = re.search(r"(-?\d+)", o[1].split(" ", 1)[1] if " " in o[1] else "")
    return float(m.group(1)) if m else None
def check(tag, host, j, want_z=None, tol=2.5, dead=False):
    p, sinks = pup(host)
    o = own(j)
    hp = own_hp(o)
    print("%s: host sees joiner puppet %s sinks=%s state=%s | joiner own %s" % (tag, p, sinks, last_state, o), flush=True)
    if tag in ("joiner died", "joiner respawned"):
        os.makedirs(os.path.join(run, "shots"), exist_ok=True)
        host.send("screenshot " + os.path.join(run, "shots", tag.replace(" ", "_") + ".png"), 120)
    if not p:
        fails.append("%s: missing puppet" % tag)
        return
    if not dead and p[3] <= 0:
        fails.append("%s: dead puppet %s" % (tag, p))
    # a puppet the game still has dying / dead (ped state 54 / 55) lies on the ground whatever its health says
    if not dead and last_state in (54, 55):
        fails.append("%s: puppet lies dead (ped state %d) with hp %.0f" % (tag, last_state, p[3]))
    # while the owner is dead the puppet stays dead (state 55 measured for the whole death, lying down); state 1 only comes
    # back with the revive once the owner has respawned
    if dead and (hp is None or hp <= 0) and last_state is not None and last_state not in (54, 55):
        fails.append("%s: owner dead but puppet ped state %d (revived or standing?)" % (tag, last_state))
    if dead:
        print("%s: full list: %s" % (tag, netview.puppets(host)), flush=True)
        # keep watching while the owner is still dead (it respawns about 6-7 s after the kill)
        for k in range(3):
            time.sleep(1)
            oh = own_hp(own(j))
            pp, _ = pup(host)
            if oh is None or oh > 0:
                print("%s +%ds: owner already respawned (hp %s), stop watching" % (tag, k + 1, oh), flush=True)
                break
            print("%s +%ds: owner hp %s, puppet %s state=%s" % (tag, k + 1, oh, pp, last_state), flush=True)
            if not pp or pp[3] > 0 or last_state not in (54, 55):
                fails.append("%s +%ds: owner dead but puppet hp %s state %s" % (tag, k + 1, pp[3] if pp else None, last_state))
            if k == 2:
                os.makedirs(os.path.join(run, "shots"), exist_ok=True)
                host.send("screenshot " + os.path.join(run, "shots", "joiner_died_late.png"), 120)
    hp = own_hp(o)
    # health sync: the puppet shows its player's real health (GET_CHAR_HEALTH is an int; the puppet's is the float)
    if hp is None:
        fails.append("%s: joiner health unreadable %r" % (tag, o[1]))
    elif abs(max(p[3], 0.0) - max(hp, 0.0)) > HP_TOL:
        fails.append("%s: HEALTH MISMATCH puppet hp %.1f vs joiner real hp %.0f" % (tag, p[3], hp))
    if dead:
        return
    zs = re.findall(r"(-?\d+\.\d+)", o[0])
    if p and len(zs) >= 3 and abs(p[2] - float(zs[2])) > tol:
        fails.append("%s: puppet z %.2f vs player z %s" % (tag, p[2], zs[2]))
try:
    host = mk(0); games.append(host); time.sleep(2)
    j = mk(1); games.append(j)
    for g in games:
        assert g.wait(900) and g.wait_player(900), "boot"
        g.skip_cutscenes(240)
    time.sleep(3)
    tp(host, 2495.0, -1682.0, 13.4); tp(j, 2497.0, -1682.0, 13.4); time.sleep(4)
    print("host:", host.send("net host %d %s" % (NET, netview.CODE), 20), flush=True); time.sleep(3)
    print("join:", j.send("net join 127.0.0.1:%d %s" % (NET, netview.CODE), 20), flush=True)
    time.sleep(12)
    check("together", host, j)
    tp(j, 1480.0, -1740.0, 13.5)  # city hall, ~1 km away
    for k in (10, 40):
        time.sleep(10 if k == 10 else 30)
        print("far +%ds: host sees" % k, pup(host), flush=True)
    tp(j, 2497.0, -1682.0, 13.4); time.sleep(10)
    check("back from far", host, j)
    tp(j, 2497.0, -1682.0, 38.0); time.sleep(10)
    check("after 25 m drop", host, j)
    for _ in range(3):
        tp(j, 1480.0, -1740.0, 13.5); time.sleep(20); tp(j, 2497.0, -1682.0, 13.4); time.sleep(8)
    check("after 3 more far trips", host, j)
    time.sleep(20)
    check("settled", host, j)
    j.send("native 0223 %s 37" % handle(j), 10); time.sleep(4)
    check("joiner set to 37 hp", host, j)
    # look at the joiner's puppet, kill the joiner, then sample every second through death and respawn (screenshots)
    tp(host, 2495.0, -1686.0, 13.4); time.sleep(3)
    os.makedirs(os.path.join(run, "shots"), exist_ok=True)
    t0 = time.time()
    j.send("native 0223 %s 0" % handle(j), 10)
    died_checked = False
    for k in range(1, 14):
        while time.time() - t0 < k:
            time.sleep(0.05)
        oh = own_hp(own(j))
        pp, _ = pup(host)
        host.send("screenshot " + os.path.join(run, "shots", "deadseq_%02d.png" % k), 120)
        print("deadseq +%ds: owner hp %s puppet %s state=%s" % (k, oh, pp, last_state), flush=True)
        if oh is not None and oh <= 0 and k >= 4:
            # owner still dead: puppet must be dead too (hp 0, ped state 54/55 = dying/dead, lying down)
            if not pp or pp[3] > 0:
                fails.append("deadseq +%ds: owner dead but puppet %s" % (k, pp))
            if last_state not in (54, 55):
                fails.append("deadseq +%ds: owner dead but puppet ped state %s (revived or standing?)" % (k, last_state))
            died_checked = True
        if oh is not None and oh > 0 and k >= 6:
            break
    if not died_checked:
        fails.append("deadseq: never sampled the owner dead after +4 s")
    time.sleep(5)
    check("joiner died", host, j, dead=True)
    t0 = time.time()
    while time.time() - t0 < 60:  # the game's own respawn (wasted -> hospital, full health)
        time.sleep(3)
        if (own_hp(own(j)) or 0) > 0:
            break
    time.sleep(6)
    tp(j, 2497.0, -1682.0, 13.4); time.sleep(10)
    check("joiner respawned", host, j)
    if last_state != 1:
        fails.append("joiner respawned: puppet ped state %s, not standing idle (1)" % last_state)
    # the respawned joiner walks (hold forward ~2.5 s): its puppet on the host must follow on foot
    before = pup(host)[0]
    print("walk key:", j.send("key W down", 10), "pad:", j.send("pad", 10), flush=True); time.sleep(2.5)
    print("while held pad:", j.send("pad", 10), "joiner:", own(j), flush=True)
    j.send("key W up", 10); time.sleep(3)
    after = pup(host)[0]
    moved = math.hypot(after[0] - before[0], after[1] - before[1]) if before and after else 0.0
    print("respawned walk: joiner own %s | host puppet %s -> %s moved %.1f m state=%s" % (own(j), before, after, moved, last_state), flush=True)
    os.makedirs(os.path.join(run, "shots"), exist_ok=True)
    host.send("screenshot " + os.path.join(run, "shots", "after_walk.png"), 120)
    if moved < 3.0:
        fails.append("joiner respawned: puppet did not walk with its player (moved %.1f m)" % moved)
    check("after respawn walk", host, j)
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
