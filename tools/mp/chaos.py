#!/usr/bin/env python3
"""chaos.py: things real players do, run against 4 hidden games (host c0, joiners c1..c3; c3 joins late, mid-chase).
Scenarios run in order in one session (SCEN=comma list to pick): vehicles, door, chase, interior, menu, emotes, alldie, passquit.
After each one, every game must still run, and every other game's view of each player (net seat and puppet) must be
within FOLLOW m of where that player is (outside interiors). Logs are scanned for asserts / crashes / stale states.
Exit 0 pass / 1 fail / 2 harness error."""
import math, os, re, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import paths  # noqa: E402
paths.no_portmap()
REPO = paths.repo()
paths.gamectl(REPO)
from gamectl import HiddenGame  # noqa: E402
iso = paths.iso(REPO)
PORT = paths.port(48600)
NET = paths.port(7820)
N = int(os.environ.get("CHAOS_N", "4"))
FOLLOW = float(os.environ.get("CHAOS_FOLLOW", "8"))
ALL = "vehicles,door,chase,interior,menu,emotes,alldie,passquit"
SCEN = [s for s in os.environ.get("SCEN", ALL).split(",") if s]
RC_MODELS = (441, 464, 465, 501, 564, 594)
VEHICLES = [int(v) for v in os.environ.get("CHAOS_VEH", "522,487,593,432,452,449,441,539").split(",")]
if "emotes" in SCEN:
    os.environ["SA_EMOTES"] = "1"
run = os.path.join(paths.runs(), time.strftime("%Y%m%d-%H%M%S") + "-chaos")
os.makedirs(run)
GX, GY, GZ = 2495.0, -1682.0, 13.4
NAMES = ["buff", "stubby", "giraffe", "weak"]

def log(*a):
    print(time.strftime("%H:%M:%S"), *a, flush=True)

def mk(i):
    data = os.path.join(run, "data", "c%d" % i)
    for sub in ("cache", "mc0", "mc1"):
        os.makedirs(os.path.join(data, sub))
    return HiddenGame(paths.exe(REPO), iso, data, PORT + i, keep=True, work=os.path.join(run, "c%d" % i), kept_note=None, timeout=60.0)

def alive(g):
    return g.proc is not None and g.proc.poll() is None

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

def seats(g):
    st = g.send("net status", 20) or ""
    out = []
    for m in re.finditer(r"\| player (\d+) active=(\d) puppet=(-?\d+) pos=(-?[\d.]+),(-?[\d.]+),(-?[\d.]+) veh=(-?\d+) states=(\d+)", st):
        out.append({"id": int(m.group(1)), "active": int(m.group(2)), "puppet": int(m.group(3)),
                    "pos": tuple(float(m.group(k)) for k in (4, 5, 6)), "veh": int(m.group(7)), "states": int(m.group(8))})
    return out

def puppets(g):
    r = g.send("puppet list", 20) or ""
    out = {}
    for m in re.finditer(r"\| (\d+) ped=(\S+) pos=(-?[\d.]+),(-?[\d.]+),(-?[\d.]+) hp=(-?\d+) veh=(\S+)", r):
        out[int(m.group(1))] = {"ped": m.group(2), "pos": tuple(float(m.group(k)) for k in (3, 4, 5)), "hp": int(m.group(6)), "veh": m.group(7)}
    return out

def tp(g, x, y, z):
    h = handle(g)
    if h:
        nat(g, "00A1 %s %.2ff %.2ff %.2ff" % (h, x, y, z))

def spawn_car(g, model, x, y, z):
    nat(g, "0247 %d" % model); nat(g, "038B")
    time.sleep(2.5)
    r = nat(g, "00A5 %d %.2ff %.2ff %.2ff $" % (model, x, y, z), 20)
    return first_int(r), r

fails, games, joined, rc = [], [], [], 2
results = {}

def check(tag, skip=(), slack=FOLLOW):
    """every joined game alive; every other game sees every player where it is"""
    bad = []
    for g in games:
        if not alive(g):
            bad.append("c%d died" % games.index(g))
    if bad:
        return bad
    pos = {i: own_pos(games[i]) for i in joined}
    views = {o: (seats(games[o]), puppets(games[o])) for o in joined}
    for i in joined:
        if i in skip or not pos[i]:
            continue
        for o in joined:
            if o == i:
                continue
            st, pp = views[o]
            near = [s for s in st if s["active"] and math.dist(s["pos"][:2], pos[i][:2]) < slack and abs(s["pos"][2] - pos[i][2]) < slack]
            if not near:
                bad.append("c%d has no live seat near c%d %s (seats %s)" % (o, i, tuple(round(v, 1) for v in pos[i]), [(s["id"], s["active"], tuple(round(v) for v in s["pos"])) for s in st]))
                continue
            s = min(near, key=lambda s: math.dist(s["pos"], pos[i]))
            p = pp.get(s["puppet"])
            if not p:
                bad.append("c%d seat %d of c%d has no puppet (puppet=%d)" % (o, s["id"], i, s["puppet"]))
            elif math.dist(p["pos"], pos[i]) > slack:
                bad.append("c%d puppet of c%d is %.1f m off (%s vs %s)" % (o, i, math.dist(p["pos"], pos[i]), tuple(round(v, 1) for v in p["pos"]), tuple(round(v, 1) for v in pos[i])))
    return bad

SEEN = set()
def new_crashes():
    out = []
    for i in range(N):
        d = os.path.join(run, "c%d" % i, "crashes")
        if os.path.isdir(d):
            for c in sorted(os.listdir(d)):
                if (i, c) not in SEEN:
                    SEEN.add((i, c))
                    try:
                        what = open(os.path.join(d, c, "crash.txt"), errors="replace").read().split("what happened:", 1)[1].strip().splitlines()[0][:140]
                    except (OSError, IndexError):
                        what = "?"
                    out.append("c%d %s: %s" % (i, c, what))
    return out

def scen(name, fn):
    if name not in SCEN:
        return
    log("=== scenario", name)
    try:
        extra = fn() or []
    except Exception as e:  # noqa: BLE001
        extra = ["%s raised %s: %s" % (name, type(e).__name__, e)]
    time.sleep(3)
    bad = extra + ["new crash report: " + c for c in new_crashes()] + check(name, skip=getattr(fn, "skip", ()))
    for o in joined:  # GSC-14d: a puppet the game thinks is a random ped gets swept and freed (puppet list: by=2)
        if o < len(games) and getattr(games[o], "proc", None) is not None and alive(games[o]):
            bys = re.findall(r"\bby=(\d+)", games[o].send("puppet list", 20) or "")
            bad += ["c%d has a puppet created-by %s (want 2)" % (o, b) for b in bys if b != "2"]
    results[name] = bad
    log("scenario", name, "PASS" if not bad else "ISSUES: " + " | ".join(bad))
    for b in bad:
        fails.append("%s: %s" % (name, b))

def triangle(g, ms=400):
    """the enter / exit button: held on the pad report (press F did not reach the on-foot controls in hidden runs)"""
    g.send("padhold 1000", 5)
    time.sleep(ms / 1000.0)
    g.send("padhold 0", 5)

def in_car(g):
    r = (g.send("ctx", 5) or "").split()
    return len(r) > 1 and r[1] in ("car", "bike", "boat", "aircraft")

def where_all(tag):
    if os.environ.get("CHAOS_PUPLOG") != "1":
        return
    for o in joined:
        log(tag, "c%d own" % o, own_pos(games[o]), "ctx", (games[o].send("ctx", 20) or "").replace(chr(10), " ")[:120])
        if os.environ.get("CHAOS_SHOTS") == "1":
            games[o].send("screenshot " + os.path.join(run, "%s-c%d.png" % (tag.replace(" ", "_"), o)), 20)

def s_vehicles():
    bad = []
    d = games[1]
    for model in VEHICLES:
        where_all("model %d start" % model)
        tp(d, GX, GY - 10, GZ)
        time.sleep(1)
        where_all("model %d after tp" % model)
        car, r = spawn_car(d, model, GX + 6, GY - 10, GZ + 1)
        where_all("model %d after spawn" % model)
        if not car:
            bad.append("model %d: create failed: %s" % (model, r.strip()[:80]))
            continue
        nat(d, "036A %s %d" % (handle(d), car))
        time.sleep(3)
        where_all("model %d after drive-in" % model)
        x, y = GX + 6, GY - 10
        z = GZ + 1 + (25 if model in (487, 593) else 0)
        for k in range(60):
            nat(d, "00AB %d %.2ff %.2ff %.2ff" % (car, x + k * 0.6, y, z), 5)
            time.sleep(0.1)
        time.sleep(2)
        if not all(alive(g) for g in games):
            bad.append("model %d: a game died: %s" % (model, [alive(g) for g in games]))
            break
        nc = new_crashes()
        if nc:
            bad += ["model %d: %s" % (model, x) for x in nc]
        # an RC car is driven from where its driver stands (its puppet stays there on foot) while GET_CHAR_COORDINATES gives
        # the RC car: the driver is left out of the follow check for the RC models
        c = check("veh%d" % model, skip=(1,) if model in RC_MODELS else (), slack=12)
        pp = {o: [p["veh"] for p in puppets(games[o]).values()] for o in joined if o != 1}
        log("model", model, "car", car, "puppet vehs", pp, "check", c or "ok")
        if os.environ.get("CHAOS_PUPLOG") == "1":
            for o in joined:
                log("model", model, "c%d own" % o, own_pos(games[o]), "ctx", (games[o].send("ctx", 20) or "").replace(chr(10), " ")[:300])
        bad += ["model %d: %s" % (model, b) for b in c]
        hold = float(os.environ.get("CHAOS_HOLD", "0"))
        if hold:
            log("model", model, "holding in the car", hold, "s"); time.sleep(hold)
            nc = new_crashes()
            log("model", model, "after hold, crashes:", nc or "none")
            bad += ["model %d (in car, before exit): %s" % (model, x) for x in nc]
        if os.environ.get("CHAOS_PUPLOG") == "1":
            log("model", model, "driver puppet list before exit:", (d.send("puppet list", 20) or "").replace(chr(10), " ")[:900])
        log("model", model, "exit")
        nat(d, "0362 %s %.2ff %.2ff %.2ff" % (handle(d), GX, GY - 4, GZ))  # out of the car
        if hold:
            time.sleep(hold)
            nc = new_crashes()
            log("model", model, "after exit, crashes:", nc or "none")
            bad += ["model %d (after exit): %s" % (model, x) for x in nc]
        time.sleep(2)
        if os.environ.get("CHAOS_PUPLOG") == "1":
            log("model", model, "driver puppet list after exit:", (d.send("puppet list", 20) or "").replace(chr(10), " ")[:900])
        if os.environ.get("CHAOS_NODELETE") != "1":
            nat(d, "00A6 %d" % car)  # delete car
        time.sleep(2)
        if os.environ.get("CHAOS_PUPLOG") == "1":
            log("model", model, "driver puppet list after delete:", (d.send("puppet list", 20) or "").replace(chr(10), " ")[:900])
    return bad

def s_door():
    d = games[1]
    racers = (2, 3) if len(games) >= 4 else (0, 2)  # max 3 games before 3 PM: the host races too
    tp(d, GX, GY - 20, GZ)
    car, r = spawn_car(d, 560, GX + 4, GY - 20, GZ + 0.5)
    if not car:
        return ["door: create failed %s" % r.strip()[:80]]
    time.sleep(2)
    # c2 and c3 both stand at the driver door and press Triangle in the same frame window
    for i, dx in zip(racers, (-1.2, -1.6)):
        tp(games[i], GX + 4 + dx, GY - 20, GZ)
    time.sleep(2)
    for i in racers:
        triangle(games[i])
    time.sleep(8)
    ctx = {i: (games[i].send("ctx", 5) or "").strip() for i in racers}
    log("door ctx", ctx)
    inside = [i for i in racers if in_car(games[i])]
    bad = []
    if not inside:
        bad.append("door race: nobody got into the car (enter never happened)")
    # and a puppet-car door race: c1 drives it, c2 and c3 press F next to it at once
    nat(d, "036A %s %d" % (handle(d), car)) if "car" not in ctx.get(racers[0], "") and "car" not in ctx.get(racers[1], "") else None
    time.sleep(2)
    for i in racers:
        triangle(games[i])
    time.sleep(8)
    log("door ctx 2", {i: (games[i].send("ctx", 5) or "").strip() for i in (1,) + racers})
    for i in racers:  # everyone out again, so the check compares people on foot
        if in_car(games[i]):
            triangle(games[i]); time.sleep(4)
    return bad

def s_chase():
    d = games[1]
    nat(d, "010D 0 4")
    car, r = spawn_car(d, 411, GX + 6, GY - 10, GZ + 1)
    if car:
        nat(d, "036A %s %d" % (handle(d), car))
    time.sleep(10)
    if N >= 4 and 3 not in joined:
        log("c3 joins mid-chase:", games[3].send("net join 127.0.0.1:%d %s" % (NET, NAMES[3]), 20))
        joined.append(3)
    for k in range(80):
        if car:
            nat(d, "00AB %d %.2ff %.2ff %.2ff" % (car, GX + 6, GY - 10 - k * 0.5, GZ + 1), 5)
        time.sleep(0.15)
    time.sleep(8)
    ws = {i: nat(games[i], "01C0 0 $").strip()[:40] for i in joined}
    log("wanted per game", ws)
    nat(d, "0110 0")  # clear wanted
    if car:
        nat(d, "0362 %s %.2ff %.2ff %.2ff" % (handle(d), GX, GY, GZ)); time.sleep(1); nat(d, "00A6 %d" % car)
    return []

def s_interior():
    d = games[1]
    h = handle(d)
    nat(d, "04BB 3"); nat(d, "0860 %s 3" % h)
    tp(d, 2495.98, -1692.08, 1014.74)
    time.sleep(12)
    p = own_pos(d)
    views = {}
    for o in joined:
        if o == 1:
            continue
        st, pp = seats(games[o]), puppets(games[o])
        near = [s for s in st if s["active"] and p and math.dist(s["pos"][:2], p[:2]) < 5]
        views[o] = [(s["id"], s["pos"], pp.get(s["puppet"])) for s in near]
    log("interior: c1 at", p, "others see", views)
    bad = []
    for o, v in views.items():
        if not v:
            bad.append("c%d lost c1's seat in the interior" % o)
            continue
        pup = v[0][2]
        if pup and p and abs(pup["pos"][2] - p[2]) > 5:
            bad.append("c%d puppet of c1 at z %.1f, player at z %.1f (fell out of the interior)" % (o, pup["pos"][2], p[2]))
    nat(d, "04BB 0"); nat(d, "0860 %s 0" % h)
    tp(d, GX + 2, GY, GZ)
    time.sleep(6)
    return bad

def s_menu():
    d = games[1]
    d.send("press Escape 150", 5)
    time.sleep(15)
    st = {o: [(s["id"], s["active"], s["states"]) for s in seats(games[o])] for o in joined if o != 1}
    log("c1 in the pause menu 15 s; others' seats", st)
    d.send("press Escape 150", 5)
    time.sleep(6)
    return []

def s_emotes():
    t0 = time.time()
    k = 0
    while time.time() - t0 < 30:
        for i in joined:
            games[i].send("emotes do %d" % (1 + (k + i) % 9), 5)
        k += 1
        time.sleep(0.25)
    log("emotes status c0:", (games[0].send("emotes", 10) or "")[:300])
    return []

def s_alldie():
    for i in joined:
        nat(games[i], "0321 %s" % handle(games[i]))
    time.sleep(25)
    hp = {i: nat(games[i], "0226 %s $" % handle(games[i])).strip()[:30] for i in joined}
    pp = {o: [(k, p["hp"]) for k, p in puppets(games[o]).items()] for o in joined}
    log("after all died: own hp", hp, "puppet hp", pp)
    bad = []
    for o, l in pp.items():
        for k, h in l:
            if h <= 0:
                bad.append("c%d puppet %d still dead 25 s later" % (o, k))
    for i in joined:
        tp(games[i], GX + 2 * i, GY, GZ)
    time.sleep(5)
    return bad

def s_passquit():
    d, p = games[1], games[2]
    tp(d, GX, GY - 10, GZ)
    car, r = spawn_car(d, 560, GX + 4, GY - 10, GZ + 0.5)
    if not car:
        return ["passquit: create failed"]
    nat(d, "036A %s %d" % (handle(d), car))
    time.sleep(3)
    pos = own_pos(d)
    tp(p, pos[0] + 2, pos[1], pos[2]) if pos else None
    time.sleep(2)
    triangle(p)
    time.sleep(6)
    log("passenger ctx", (p.send("ctx", 5) or "").strip())
    bad = [] if in_car(p) else ["passquit: the passenger never got in (rideAlong did not seat c2)"]
    for k in range(40):
        nat(d, "00AB %d %.2ff %.2ff %.2ff" % (car, GX + 4 + k * 0.5, GY - 10, GZ + 0.5), 5)
        time.sleep(0.1)
    log("killing passenger c2 (no bye)")
    p.proc.kill()
    joined.remove(2)
    time.sleep(15)
    st = {o: [(s["id"], s["active"]) for s in seats(games[o])] for o in joined}
    log("after passenger quit, seats", st)
    games.remove(p)
    games.insert(2, type("Dead", (), {"proc": None, "stop": lambda self: None})())
    return bad
s_passquit.skip = ()

def s_aipass():
    """a player rides as a passenger in a car an AI ped drives (story missions do this: Sweet drives CJ): the others must
    still see that player where the car is"""
    d = games[1]
    tp(d, GX, GY - 10, GZ)
    nat(d, "0247 7")
    car, r = spawn_car(d, 400, GX + 4, GY - 10, GZ + 0.5)
    if not car:
        return ["aipass: create failed %s" % r.strip()[:80]]
    nat(d, "0430 %s %d 0" % (handle(d), car))
    rr = nat(d, "0129 %d 4 7 $" % car, 20)
    drv = first_int(rr)
    log("aipass 0129 reply", rr.strip()[:120])
    if not drv:
        nat(d, "00A6 %d" % car)
        return ["aipass: no AI driver: %s" % rr.strip()[:80]]
    time.sleep(3)
    log("aipass driver", drv, "c1 ctx", (d.send("ctx", 5) or "").strip())
    bad = [] if in_car(d) else ["aipass: c1 never got in as a passenger"]
    for k in range(60):
        nat(d, "00AB %d %.2ff %.2ff %.2ff" % (car, GX + 4 + k * 0.8, GY - 10, GZ + 0.5), 5)
        time.sleep(0.1)
    time.sleep(3)
    c = check("aipass", slack=12)
    pp = {o: [p["veh"] for p in puppets(games[o]).values()] for o in joined if o != 1}
    log("aipass puppet vehs", pp, "check", c or "ok")
    bad += c
    nat(d, "0362 %s %.2ff %.2ff %.2ff" % (handle(d), GX, GY - 4, GZ))
    time.sleep(3)
    nat(d, "00A6 %d" % car)
    time.sleep(2)
    return bad
s_aipass.skip = ()

def s_enter1():
    """one game, no one else: which input gets CJ into a car next to him in a hidden run (harness self-test)"""
    d = games[1]
    out = {}
    for name, how in (("padhold400", lambda: triangle(d, 400)), ("padhold1500", lambda: triangle(d, 1500)),
                      ("pressF", lambda: d.send("press F 300", 10)), ("pressEnter", lambda: d.send("press Return 300", 10))):
        tp(d, GX, GY - 20, GZ)
        car, r = spawn_car(d, 560, GX + 2.2, GY - 20, GZ + 0.5)
        time.sleep(2)
        how()
        time.sleep(6)
        out[name] = (d.send("ctx", 5) or "").strip()
        if in_car(d):
            nat(d, "0362 %s %.2ff %.2ff %.2ff" % (handle(d), GX, GY - 4, GZ)); time.sleep(2)
        nat(d, "00A6 %d" % car) if car else None
        time.sleep(1)
    log("enter1", out)
    return [] if any(" car " in v + " " for v in out.values()) else ["enter1: no input got CJ into the car: %s" % out]
s_enter1.skip = ()

def s_int2():
    """two players inside CJ's house (interior 3): does each see the other? screenshots + positions (step 5 diagnosis)"""
    a, b = games[1], games[2]
    for g, (x, y) in ((a, (2495.98, -1692.08)), (b, (2495.98, -1695.0))):
        h = handle(g)
        nat(g, "04BB 3"); nat(g, "0860 %s 3" % h)
        tp(g, x, y, 1014.74)
    time.sleep(3)
    nat(b, "0173 %s 0.0f" % handle(b))     # c2 faces north, toward c1
    nat(a, "0173 %s 180.0f" % handle(a))   # c1 faces south, toward c2
    time.sleep(8)
    for i, g in ((1, a), (2, b)):
        g.send("screenshot " + os.path.join(run, "int2-c%d.png" % i), 20)
        log("int2 c%d own" % i, own_pos(g), "puppets", (g.send("puppet list", 20) or "").replace(chr(10), " ")[:400])
    for g in (a, b):
        h = handle(g); nat(g, "04BB 0"); nat(g, "0860 %s 0" % h)
    tp(a, GX + 2, GY, GZ); tp(b, GX + 4, GY, GZ)
    time.sleep(6)
    return []
s_int2.skip = (1, 2)

def s_tpstorm():
    """every game teleports its CJ in short hops around the others, many times (the F5 trainer's teleport is the same call)"""
    bad = []
    for k in range(int(os.environ.get("CHAOS_CYCLES", "40"))):
        for i in joined:
            a = (k * 37 + i * 90) % 360
            tp(games[i], GX + 15 * math.cos(math.radians(a)), GY + 15 * math.sin(math.radians(a)), GZ)
        time.sleep(1.5)
        nc = new_crashes()
        if nc:
            log("tpstorm hop", k, "crashes", nc)
            bad += ["hop %d: %s" % (k, x) for x in nc]
            break
    log("tpstorm done")
    return bad

FAR = [(1970.0, -1730.0, 13.5), (2230.0, -1260.0, 24.0), (2480.0, -1960.0, 13.5)]
def s_pedclear():
    """joiners leave the host's streets (they make their own people), come back (they clear theirs), K times"""
    bad = []
    for k in range(int(os.environ.get("CHAOS_CYCLES", "8"))):
        for j, i in enumerate([i for i in joined if i != 0]):
            tp(games[i], *FAR[j % len(FAR)])
        time.sleep(12)
        for j, i in enumerate([i for i in joined if i != 0]):
            tp(games[i], GX + 2 + 2 * j, GY + 3, GZ)
        time.sleep(8)
        nw = {i: re.search(r"cleared=(\d+)", games[i].send("networld", 10) or "") for i in joined}
        nc = new_crashes()
        log("pedclear cycle", k, "cleared", {i: (m.group(1) if m else "?") for i, m in nw.items()}, "crashes", nc or "none")
        bad += ["cycle %d: %s" % (k, x) for x in nc]
        if nc or not all(alive(g) for g in games):
            break
    return bad

try:
    for i in range(N):
        games.append(mk(i)); time.sleep(2)
    for g in games:
        assert g.wait(900) and g.wait_player(900), "boot"
        g.skip_cutscenes(240)
    time.sleep(3)
    for i, g in enumerate(games):
        tp(g, GX + 2 * i, GY, GZ)
    time.sleep(3)
    OFFLINE = os.environ.get("CHAOS_OFFLINE") == "1"  # control: the same scenario with no network at all
    if OFFLINE:
        joined.extend(range(N)); check = lambda tag, skip=(), slack=FOLLOW: [("c%d died" % k) for k, g in enumerate(games) if not alive(g)]  # noqa: E731
    else:
        log("host:", games[0].send("net host %d %s" % (NET, NAMES[0]), 20)); joined.append(0); time.sleep(3)
    late = 3 if (N >= 4 and "chase" in SCEN) else None
    for i in range(1, N) if not OFFLINE else []:
        if i == late:
            continue
        log("join c%d:" % i, games[i].send("net join 127.0.0.1:%d %s" % (NET, NAMES[i]), 20)); joined.append(i); time.sleep(3)
    time.sleep(10)
    base = check("baseline")
    log("baseline", base or "ok")
    if base:
        fails += ["baseline: " + b for b in base]
    rc = 0
    order = {"vehicles": s_vehicles, "door": s_door, "chase": s_chase, "interior": s_interior, "menu": s_menu,
             "emotes": s_emotes, "alldie": s_alldie, "passquit": s_passquit, "pedclear": s_pedclear, "tpstorm": s_tpstorm, "aipass": s_aipass, "enter1": s_enter1, "int2": s_int2}
    for name in SCEN:
        if name in order:
            if not all(alive(g) for g in games if g.proc is not None):
                fails.append("skipped %s: a game is gone" % name); continue
            scen(name, order[name])
            if name == "chase" and late is not None and late not in joined:
                joined.append(late)
except BaseException as e:  # noqa: BLE001
    log("error:", type(e).__name__, e)
    rc = 2
finally:
    for g in games:
        try:
            g.stop()
        except BaseException:  # noqa: BLE001
            pass
    pat = re.compile(r"assert|abort|fatal|SIGSEGV|EXC_BAD|stale state applied|read request failed|unhandled", re.I)
    hits = {}
    for i in range(N):
        w = os.path.join(run, "c%d" % i)
        for dp, _, fs in os.walk(w):
            for f in fs:
                if f.endswith(".log"):
                    for line in open(os.path.join(dp, f), errors="replace"):
                        if pat.search(line):
                            hits.setdefault("c%d" % i, []).append(line.strip()[:160])
                if f.startswith("crash") or f.endswith((".ips", ".crash")):
                    hits.setdefault("c%d" % i, []).append("CRASH FILE " + f)
    for k, v in hits.items():
        log("log hits", k, len(v), v[:5])
    if any("CRASH FILE" in x for v in hits.values() for x in v):
        fails.append("crash files: %s" % {k: [x for x in v if 'CRASH' in x] for k, v in hits.items()})
log("results:", {k: ("PASS" if not v else "%d issues" % len(v)) for k, v in results.items()})
if rc == 0 and fails:
    rc = 1
print("PASS" if rc == 0 else "FAIL: " + "; ".join(fails), "run:", run, flush=True)
sys.exit(rc)
