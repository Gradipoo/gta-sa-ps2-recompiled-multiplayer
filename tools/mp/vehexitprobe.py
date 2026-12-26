#!/usr/bin/env python3
"""vehexitprobe.py: regression test for puppets staying stuck inside vehicles after a remote player exits
(especially mid-air aircraft / trams / far warps) or switches directly into a different vehicle model.
Runs 3 hidden clients (host c0, driver c1, observer c2).
Unpatched (f1c8504): puppets stay trapped in Maverick (487) / Tram (449) with want=0 out=0 ~39m away after c1 exits,
and stay stuck in model 400 when c1 warps directly into model 560.
Patched: puppets exit promptly (within 5s, <=8m of c1) and switch cleanly to the new vehicle model (within 8s).
Exit 0 pass / 1 fail / 2 harness error."""
import math, os, re, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import paths  # noqa: E402
import netview  # noqa: E402  (tools/netview.py)
paths.no_portmap()
REPO = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 and not sys.argv[1].startswith("--") else paths.repo()
paths.gamectl(REPO)
from gamectl import HiddenGame  # noqa: E402

iso = paths.iso(REPO)
PORT = paths.port(48650)
NET = paths.port(7850)
GX, GY, GZ = 2495.0, -1682.0, 13.4
run = os.path.join(paths.runs(), time.strftime("%Y%m%d-%H%M%S") + "-vehexitprobe")
os.makedirs(run)

def log(*a):
    print(time.strftime("%H:%M:%S"), *a, flush=True)

def mk(i):
    data = os.path.join(run, "data", "c%d" % i)
    for sub in ("cache", "mc0", "mc1"):
        os.makedirs(os.path.join(data, sub))
    return HiddenGame(paths.exe(REPO), iso, data, PORT + i, keep=True, work=os.path.join(run, "c%d" % i), kept_note=None, timeout=60.0)

def nat(g, s, t=10):
    return g.send("native " + s, t) or ""

def first_int(r):
    m = re.search(r"\bok\s+(-?\d+)", r) or re.search(r"(-?\d+)", r.split(" ", 1)[1] if " " in r else "")
    return int(m.group(1)) if m else None

def handle(g):
    r = nat(g, "01F5 0 $")
    try:
        return r.split()[1].split("(")[0]
    except IndexError:
        return None

def own_pos(g):
    h = handle(g)
    if not h:
        return None
    for _ in range(5):
        r = nat(g, "00A0 %s $ $ $" % h) or ""
        v = re.findall(r"(-?\d+(?:\.\d+)?)", r.split(" ", 1)[1] if " " in r else "")
        if len(v) >= 3:
            return tuple(float(x) for x in v[:3])
        time.sleep(0.3)
    return None

def dist(a, b):
    return math.sqrt(sum((x - y) ** 2 for x, y in zip(a, b)))

def seat_for(g, pid):
    st = netview.status(g) or ""
    for m in re.finditer(r"\| player (\d+) active=(\d) puppet=(-?\d+) pos=(-?[\d.]+),(-?[\d.]+),(-?[\d.]+) veh=(-?\d+)", st):
        if int(m.group(1)) == pid:
            return {"active": int(m.group(2)), "puppet": int(m.group(3)),
                    "pos": tuple(float(m.group(k)) for k in (4, 5, 6)), "veh": int(m.group(7))}
    return None

def puppet_row(g, idx):
    r = netview.puppets(g) or ""
    row = next((seg for seg in r.split(" | ")[1:] if seg.split(" ", 1)[0] == str(idx)), None)
    if row is None:
        return None
    d = dict(tok.split("=", 1) for tok in row.split() if "=" in tok)
    if "pos" in d:
        d["pos_t"] = tuple(float(x) for x in d["pos"].split(","))
    if "carpos" in d:
        d["carpos_t"] = tuple(float(x) for x in d["carpos"].split(","))
    return d

def spawn_car(g, model, x, y, z):
    nat(g, "0247 %d" % model)
    nat(g, "038B", 20)
    time.sleep(2.5)
    r = nat(g, "00A5 %d %.2ff %.2ff %.2ff $" % (model, x, y, z), 20)
    time.sleep(1.0)
    return first_int(r), r

def warp_in(g, car):
    for _ in range(3):
        nat(g, "036A %s %d" % (handle(g), car))
        time.sleep(2.0)
        c = (g.send("ctx", 10) or "").strip()
        if not c.startswith("ok foot"):
            return True
    return False

def spawn_and_enter(g, model, x, y, z):
    for attempt in range(3):
        car, r = spawn_car(g, model, x, y, z)
        if car and warp_in(g, car):
            return car
        if car:
            nat(g, "00A6 %d" % car)
        time.sleep(1.5)
    raise AssertionError("c1 failed to spawn/enter model %d" % model)

def wait_boarded(games, expected_model, timeout=15.0):
    t0 = time.time()
    while time.time() - t0 < timeout:
        ok = True
        for o in (0, 2):
            s = seat_for(games[o], 1)
            if not s or s["puppet"] < 0:
                ok = False; break
            pr = puppet_row(games[o], s["puppet"])
            if not pr or pr.get("carpos") == "0.0,0.0,0.0" or int(pr.get("model", "0")) != expected_model:
                ok = False; break
        if ok:
            return True
        time.sleep(0.5)
    return False

games = []
fails = []
rc = 2
try:
    for i in range(3):
        games.append(mk(i))
        time.sleep(2)
    for g in games:
        assert g.wait(900) and g.wait_player(900), "boot"
        g.skip_cutscenes(240)
        g.settle_intro(240, 25)  # the screenshot test can miss the intro: a game still in it moves nothing (seen in vehexitprobe)
    time.sleep(2)
    for i, g in enumerate(games):
        nat(g, "00A1 %s %.2ff %.2ff %.2ff" % (handle(g), GX + 2 * i, GY, GZ))
    time.sleep(2)
    log("host:", games[0].send("net host %d %s" % (NET, netview.CODE), 20).strip())
    for i in (1, 2):
        log("join c%d:" % i, games[i].send("net join 127.0.0.1:%d %s" % (NET, netview.CODE), 20).strip())
    # wait until all 3 see each other with puppets
    t0 = time.time()
    while time.time() - t0 < 45:
        if all(seat_for(games[o], 1) and seat_for(games[o], 1)["puppet"] >= 0 for o in (0, 2)):
            break
        time.sleep(1)
    assert all(seat_for(games[o], 1) and seat_for(games[o], 1)["puppet"] >= 0 for o in (0, 2)), "join/puppets"
    d = games[1]

    # Test 1 & 2: Maverick (487) airborne exit + Tram (449) far exit
    for model, dz in ((487, 25.0), (449, 0.0)):
        nat(d, "00A1 %s %.2ff %.2ff %.2ff" % (handle(d), GX, GY - 10, GZ))
        time.sleep(1)
        car = spawn_and_enter(d, model, GX + 6, GY - 10, GZ + 1)
        for k in range(25):
            nat(d, "00AB %d %.2ff %.2ff %.2ff" % (car, GX + 6 + k * 1.4, GY - 10, GZ + 1 + dz), 5)
            time.sleep(0.15)
        boarded = wait_boarded(games, model, timeout=15.0)
        log("model %d boarded=%s c1=%s" % (model, boarded, own_pos(d)))
        if not boarded:
            fails.append("model %d: observers did not board puppet" % model)
        # c1 warps out back to Grove Street
        nat(d, "0362 %s %.2ff %.2ff %.2ff" % (handle(d), GX, GY - 4, GZ))
        time.sleep(5)
        p1 = own_pos(d)
        for o in (0, 2):
            s = seat_for(games[o], 1)
            pr = puppet_row(games[o], s["puppet"])
            dd = dist(pr["pos_t"], p1) if (pr and p1) else 9999.0
            in_veh = pr.get("carpos") != "0.0,0.0,0.0" if pr else True
            log("model %d after-exit c%d: dist=%.1fm in_veh=%s want=%s out=%s st=%s pos=%s carpos=%s" % (
                model, o, dd, in_veh, pr.get("want"), pr.get("out"), pr.get("state"), pr.get("pos"), pr.get("carpos")))
            if in_veh or dd > 8.0:
                fails.append("model %d: c%d puppet stuck after exit (dist=%.1fm, in_veh=%s, out=%s, st=%s)" % (
                    model, o, dd, in_veh, pr.get("out"), pr.get("state")))
        nat(d, "00A6 %d" % car)
        time.sleep(1.5)

    # Test 3: Quick vehicle switch (400 -> 560)
    nat(d, "00A1 %s %.2ff %.2ff %.2ff" % (handle(d), GX, GY - 10, GZ))
    time.sleep(1)
    c_a = spawn_and_enter(d, 400, GX + 6, GY - 10, GZ + 1)
    b_a = wait_boarded(games, 400, timeout=15.0)
    log("switch phase1 (400) boarded=%s" % b_a)
    if not b_a:
        fails.append("switch: observers did not board initial model 400")
    # Quick vehicle switch: warp out of 400 and right into 560
    nat(d, "0362 %s %.2ff %.2ff %.2ff" % (handle(d), GX + 2, GY - 14, GZ + 1))
    time.sleep(0.5)
    c_b = spawn_and_enter(d, 560, GX + 6, GY - 14, GZ + 1) 
    for k in range(15):
        nat(d, "00AB %d %.2ff %.2ff %.2ff" % (c_b, GX + 6 + k * 1.2, GY - 14, GZ + 1), 5)
        time.sleep(0.15)
    time.sleep(5)
    p1 = own_pos(d)
    for o in (0, 2):
        s = seat_for(games[o], 1)
        pr = puppet_row(games[o], s["puppet"])
        dd = dist(pr["pos_t"], p1) if (pr and p1) else 9999.0
        # verify the actual vehicle model in guest RAM by checking carpos vs p1 and boards >= prev + 1
        # better: check puppet's vehicle model directly via peek on veh+0x22
        veh_hex = pr.get("veh", "00000000")
        actual_model = 0
        if veh_hex != "00000000":
            pk = games[o].send("puppet peek %x 1" % (int(veh_hex, 16) + 0x22), 10) or ""
            toks = pk.split()
            if len(toks) >= 2 and toks[0] == "ok":
                actual_model = int(toks[1], 16)
        log("switch phase2 (560) c%d: dist=%.1fm actual_model=%d want=%s boards=%s out=%s carpos=%s" % (
            o, dd, actual_model, pr.get("want"), pr.get("boards"), pr.get("out"), pr.get("carpos")))
        in_veh = pr.get("carpos") != "0.0,0.0,0.0" if pr else False
        if not in_veh or actual_model != 560 or dd > 12.0:
            fails.append("switch: c%d puppet stuck in model %d instead of 560 (dist=%.1fm, boards=%s, out=%s)" % (
                o, actual_model, dd, pr.get("boards"), pr.get("out")))
    nat(d, "0362 %s %.2ff %.2ff %.2ff" % (handle(d), GX, GY - 4, GZ))
    time.sleep(1)
    nat(d, "00A6 %d" % c_a)
    nat(d, "00A6 %d" % c_b)

    rc = 1 if fails else 0
    if fails:
        log("FAIL:", "; ".join(fails), "run:", run)
    else:
        log("PASS: all vehicle exit & switch checks passed; run:", run)
finally:
    for g in games:
        try:
            g.close()
        except Exception:
            pass
sys.exit(rc)

