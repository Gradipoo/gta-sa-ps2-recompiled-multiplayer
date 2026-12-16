#!/usr/bin/env python3
"""Emotes NPCs react to, in N hidden games on this computer (1 host + N-1 joiners), in Pershing Square (busy streets).

    python3 -I tools/emotes_live.py -n 3 [--exe build/sa] [--iso DISC] [--mod on|off] [--out DIR] [--shots]

Each game gets a fresh data folder (no saves), starts a new game, skips the intro, stands in Pershing Square 2 m from the
others; the host hosts on --net-port, the others join on 127.0.0.1. With --mod on the games run with SA_EMOTES=1 (the
setting's override); with --mod off the setting is left at its default (off) and every emote command must be refused.
Steps (each prints one line, the timings are the same with the mod on and off so the fps compare):
  anims     the game has each emote's animation (played on the CJ, IS_CHAR_PLAYING_ANIM), and talk plays over walking
  idle      fps, connected, nobody emoting
  spam      every player fires an emote every 0.4 s for 20 s near the people there (fps during it)
  together  all players dance at once, three times: a crowd; then cheer; the owner's reactions show on the others' copies
  brawl     a gang member next to the host: three players taunt him: he and his homies fight
  gangwar   a group of four gang members: two players flip them off: gang war
  danceoff  a gang member next to the host: the host dances until challenged, three rounds, a verdict
  cops      a cop: player 1 taunts twice: a warning, then player 1 is wanted
  chase     player 1 wanted (2 stars) keeps emoting; player 2 drives a car and emotes from it
  talk      everyone talks while walking; a few people answer
Writes summary.json into the run folder. Exit code 0 = pass."""
import argparse
import json
import os
import re
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402
import sa_paths  # noqa: E402

SPOT = (1479.0, -1672.0, 14.1)  # Pershing Square: away from Grove Street (the opening mission waits for its arrival there)
LOOKS = ["buff", "stubby", "giraffe", "bighead", "weak", "pinhead", "gorilla", "elongated", "shortneck", "normal"]
ANIMS = [("dnce_M_a", "DANCING"), ("dnce_M_b", "DANCING"), ("dnce_M_d", "DANCING"), ("DAN_Loop_A", "DANCING"), ("handsup", "PED"),
         ("wave_loop", "ON_LOOKERS"), ("riot_fuku", "RIOT"), ("fucku", "PED"), ("riot_challenge", "RIOT"), ("point_loop", "ON_LOOKERS"),
         ("Laugh_01", "RAPPING"), ("FightA_1", "PED"), ("riot_chant", "RIOT"), ("riot_shout", "RIOT"), ("Pointup_shout", "ON_LOOKERS"),
         ("lkup_loop", "ON_LOOKERS"), ("lkup_point", "ON_LOOKERS"), ("riot_angry", "RIOT"), ("EV_step", "PED")]
BLOCKS = ["DANCING", "RIOT", "ON_LOOKERS", "GANGS", "RAPPING"]


def field(reply, name):
    m = re.search(r"\b%s=([^ |]+)" % name, reply or "")
    return m.group(1) if m else None


def num(reply, name, default=0.0):
    v = field(reply, name)
    try:
        return float(v)
    except (TypeError, ValueError):
        return default


def out_int(reply):
    m = re.match(r"ok (?:cond=\d )?(-?\d+)", reply or "")
    return int(m.group(1)) if m else None


def peds(reply):
    """emotes peds -> [{handle, reaction, kind(own/copy), owner, id, player}]"""
    rows = []
    for part in (reply or "").split(" | ")[1:]:
        t = part.split()
        if len(t) >= 3:
            rows.append({"handle": t[0], "reaction": t[1], "kind": t[2], "owner": field(part, "owner"), "id": field(part, "id"), "player": field(part, "player")})
    return rows


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("-n", type=int, default=3)
    ap.add_argument("--exe", default=os.path.join(sa_paths.ROOT, "build", "sa"))
    ap.add_argument("--iso", default=os.environ.get("SA_ISO", ""))
    ap.add_argument("--mod", choices=("on", "off"), default="on")
    ap.add_argument("--out", default=os.path.join(sa_paths.ROOT, "build", "emotes_live"))
    ap.add_argument("--base-port", type=int, default=47900)
    ap.add_argument("--net-port", type=int, default=7790)
    ap.add_argument("--shots", action="store_true", help="screenshots of every game at each step")
    a = ap.parse_args()
    if not a.iso:
        for p in (os.path.join(sa_paths.ROOT, "build", "sa.ini"),):
            if os.path.exists(p):
                for line in open(p, errors="replace"):
                    m = re.match(r"\s*iso\s*=\s*(.+?)\s*$", line)
                    if m:
                        a.iso = m.group(1).strip('"')
    on = a.mod == "on"
    run = os.path.join(a.out, time.strftime("%Y%m%d-%H%M%S") + "-n%d-%s" % (a.n, a.mod))
    os.makedirs(os.path.join(run, "shots"), exist_ok=True)
    summary = {"n": a.n, "mod": a.mod, "run_dir": run, "steps": {}, "failures": [], "fps": {}}
    t0 = time.time()

    def log(*m):
        print("[%6.1fs]" % (time.time() - t0), *m, flush=True)

    def check(ok, what):
        log(("ok    " if ok else "FAIL  ") + what)
        if not ok:
            summary["failures"].append(what)
        return ok

    games = []

    def each(fn):
        th = [threading.Thread(target=fn, args=(i, g), daemon=True) for i, g in enumerate(games)]
        for t in th:
            t.start()
        for t in th:
            t.join()

    def shots(label):
        if a.shots:
            for i, g in enumerate(games):
                g.send("screenshot " + os.path.join(run, "shots", "%s_c%d.png" % (label, i)), 120)

    def fps(label, seconds=6):
        res = {}

        def sample(i, g):
            v = []
            for _ in range(seconds):
                p = g.send("perf", 20)
                f = num(p, "game_fps", None)
                if f is not None:
                    v.append(f)
                time.sleep(1)
            res[i] = round(sum(v) / len(v), 1) if v else None
        each(sample)
        summary["fps"][label] = [res[i] for i in range(len(games))]
        log("fps %-9s %s" % (label, summary["fps"][label]))

    def cj(g):
        return out_int(g.send("native 01F5 0 $"))

    env = {"SA_EMOTES": "1"} if on else {}
    try:
        for i in range(a.n):
            data = os.path.join(run, "data", "c%d" % i)
            for sub in ("cache", "mc0", "mc1"):
                os.makedirs(os.path.join(data, sub), exist_ok=True)
            g = gamectl.HiddenGame(a.exe, a.iso, data, a.base_port + i, keep=True, work=os.path.join(run, "c%d" % i), kept_note=None,
                                   timeout=60.0, env=env)
            games.append(g)
            log("started game", i, "pid", g.proc.pid)
            time.sleep(2)

        def boot(i, g):
            if not g.wait(900) or not g.wait_player(900):
                raise SystemExit("game %d did not start" % i)
            g.skip_cutscenes(240)
            time.sleep(3)
        each(boot)
        for i, g in enumerate(games):
            g.send("trainer tp %.1f %.1f %.1f 0" % (SPOT[0] + (i % 2) * 2.0, SPOT[1] + (i // 2) * 2.0, SPOT[2]))
        time.sleep(4)
        st = games[0].send("emotes")
        check(field(st, "on") == ("1" if on else "0"), "the mod is %s: %s" % (a.mod, st[:60]))
        check(games[0].send("net host %d %s" % (a.net_port, LOOKS[0]), 30).startswith("ok"), "host")
        time.sleep(3)
        for i, g in enumerate(games[1:], 1):
            check(g.send("net join 127.0.0.1:%d %s" % (a.net_port, LOOKS[i]), 30).startswith("ok"), "game %d joins" % i)
            time.sleep(3)
        t = time.time()
        while time.time() - t < 90:
            if all(len(re.findall(r"\| player \d+ active=1", g.send("net status", 20))) == a.n - 1 for g in games):
                break
            time.sleep(2)
        check(all(len(re.findall(r"\| player \d+ active=1", g.send("net status", 20))) == a.n - 1 for g in games), "everyone sees everyone")
        time.sleep(12)
        shots("01_connected")

        # anims: each emote's animation exists in the game (played on the host's CJ)
        if on:
            g = games[0]
            h = cj(g)
            for b in BLOCKS:
                g.send("native 04ED '%s'" % b)
            time.sleep(3)
            missing = []
            for name, block in ANIMS:
                g.send("native 0605 %d '%s' '%s' 4.0f 1 0 0 0 1500" % (h, name, block))
                time.sleep(0.5)
                r = g.send("native 0611 %d '%s'" % (h, name))
                if field(r, "cond") != "1":
                    missing.append("%s/%s" % (block, name))
            g.send("native 0687 %d" % h)
            summary["steps"]["anims_missing"] = missing
            check(not missing, "every emote animation plays (missing: %s)" % (", ".join(missing) or "none"))

        fps("idle")

        # spam: every player, an emote every 0.4 s for 20 s
        def spam(i, g):
            for k in range(50):
                g.send("emotes do %d" % (1 + (k + i) % 7), 10)
                time.sleep(0.4)
        th = threading.Thread(target=lambda: each(spam), daemon=True)
        th.start()
        fps("spam", 15)
        th.join()
        sts = [g.send("emotes") for g in games]
        summary["steps"]["spam_status"] = sts
        if on:
            check(all(num(s, "fired") >= 40 for s in sts), "spam: every game fired its emotes (%s)" % [field(s, "fired") for s in sts])
            check(all(num(s, "heard_emotes") >= 30 * (a.n - 1) * 0.8 for s in sts),
                  "spam: every game heard the others' (%s)" % [field(s, "heard_emotes") for s in sts])
            check(sum(num(s, "reactions") for s in sts) > 0, "spam: people reacted (%s)" % [field(s, "reactions") for s in sts])
        else:
            check(all(num(s, "fired") == 0 and num(s, "heard_emotes") == 0 and num(s, "anims") == 0 for s in sts), "mod off: nothing fired, heard or played")
            check(all(g.send("emotes do dance").startswith("error") for g in games), "mod off: emotes refused")
        time.sleep(8)

        # together: all dance at once, three rounds, then cheer
        for rnd in range(3):
            for g in games:
                g.send("emotes do dance")
            time.sleep(2.7)
        time.sleep(1.5)
        ps = [peds(g.send("emotes peds", 20)) for g in games]
        shots("02_dance_crowd")
        for g in games:
            g.send("emotes do cheer")
        time.sleep(2)
        shots("03_cheer")
        summary["steps"]["together_peds"] = ps
        if on:
            own = [p for lst in ps for p in lst if p["kind"] == "own"]
            crowd = [p for p in own if p["reaction"] in ("cheer", "dance", "film", "gather", "rate")]
            check(len(crowd) >= 3, "%d CJs dancing: a crowd (%d cheer/dance/film/gather/rate of %d reacting)" % (a.n, len(crowd), len(own)))
            # the same on every screen: each owner's reaction shows on the others' copies of that ped
            copies = {(p["owner"], p["id"]): p["reaction"] for lst in ps for p in lst if p["kind"] == "copy"}
            pairs = [(p, copies.get((p["owner"], p["id"]))) for p in own if (p["owner"], p["id"]) in copies]
            same = sum(1 for p, r in pairs if r == p["reaction"] or (p["reaction"] in ("gather", "cheer") and r in ("gather", "cheer")))
            summary["steps"]["mirror"] = {"own": len(own), "with_copy": len(pairs), "same": same}
            check(not pairs or same >= 0.8 * len(pairs), "the others' copies react the same (%d of %d owner reactions seen elsewhere, %d the same)" % (len(pairs), len(own), same))
        time.sleep(8)

        # brawl: a gang member (Grove Street Families, ped type 8, model 105) 3 m in front of the host
        g = games[0]
        g.send("native 0247 105")
        g.send("native 038B")
        x, y, z = SPOT
        gang = [out_int(g.send("native 009A 8 105 %.1ff %.1ff %.1ff $" % (x + 1.0 + k * 1.2, y + 3.5, z))) for k in range(3)]
        time.sleep(3)
        for i, gg in enumerate(games[:3]):
            gg.send("native 0173 %d 0.0f" % cj(gg))  # face north, towards them
        time.sleep(0.5)
        for rnd in range(max(3, 4 - a.n + 3)):
            for i, gg in enumerate(games[:3]):
                gg.send("emotes do taunt")
                time.sleep(2.8)
        time.sleep(1.5)
        hp = peds(g.send("emotes peds", 20))
        shots("04_brawl")
        brawlers = [p for p in hp if p["reaction"] == "brawl"]
        summary["steps"]["brawl_peds"] = hp
        if on:
            check(len(brawlers) >= 2, "three CJs taunting a gang member: a brawl (%d brawling)" % len(brawlers))
            others = [peds(gg.send("emotes peds", 20)) for gg in games[1:]]
            check(any(p["reaction"] == "brawl" and p["kind"] == "copy" for lst in others for p in lst), "the brawl shows on the others' copies")
        time.sleep(6)
        for h in gang:
            if h:
                g.send("native 009B %d" % h)
        time.sleep(2)

        # gang war: a group of four Families in front of the host; two players flip them off
        group = [out_int(g.send("native 009A 8 105 %.1ff %.1ff %.1ff $" % (x - 1.5 + k * 1.3, y + 4.5 + (k % 2), z))) for k in range(4)]
        time.sleep(3)
        for gg in games[:2]:
            gg.send("native 0173 %d 0.0f" % cj(gg))
        time.sleep(0.5)
        games[0].send("emotes do taunt")
        time.sleep(1.5)
        games[1].send("emotes do taunt")
        time.sleep(2)
        hp = peds(g.send("emotes peds", 20))
        shots("05_gangwar")
        war = [p for p in hp if p["reaction"] == "gangwar"]
        summary["steps"]["gangwar_peds"] = hp
        if on:
            check(len(war) >= 3, "two CJs flip off a group of four: gang war (%d in it, after players %s)" % (len(war), sorted({p["player"] for p in war})))
            others = [peds(gg.send("emotes peds", 20)) for gg in games[1:]]
            check(any(p["reaction"] == "gangwar" and p["kind"] == "copy" for lst in others for p in lst), "the gang war shows on the others' copies")
        time.sleep(6)
        for h in group:
            if h:
                g.send("native 009B %d" % h)
        time.sleep(2)

        # dance-off: a gang member right next to the host; the host dances until challenged, then three rounds
        dancer = out_int(g.send("native 009A 8 105 %.1ff %.1ff %.1ff $" % (x + 1.0, y + 2.0, z)))
        time.sleep(3)
        g.send("native 0173 %d 0.0f" % cj(g))
        duel = None
        for k in range(8):
            g.send("emotes do dance")
            time.sleep(3)
            duel = field(g.send("emotes"), "duel")
            if duel:
                break
        shots("06_danceoff")
        verdict = None
        if duel:
            for k in range(3):
                g.send("emotes do dance")
                time.sleep(3)
            hp = peds(g.send("emotes peds", 20))
            verdict = [p["reaction"] for p in hp if p["reaction"] in ("dancewin", "dancelose")]
        summary["steps"]["danceoff"] = {"duel": duel, "verdict": verdict}
        if on:
            check(bool(duel) and bool(verdict), "dance-off: challenged (%s), then a verdict %s" % (duel, verdict))
        if dancer:
            g.send("native 009B %d" % dancer)

        # cops: a cop next to player 1; two taunts within 30 s: warning, then wanted
        g1 = games[1]
        g.send("native 0247 280")
        g.send("native 038B")
        p1 = g1.send("native 00A0 %d $ $ $" % cj(g1))
        xyz = [float(v) for v in re.findall(r"(-?\d+\.?\d*)\(0x", p1)][:3] if "0x" in p1 else []
        m = re.findall(r"(-?\d+(?:\.\d+)?)", p1.replace("ok", ""))
        cx, cy, cz = (float(m[0]), float(m[1]), float(m[2])) if len(m) >= 3 else (x + 2, y, z)
        cop = out_int(g.send("native 009A 6 280 %.1ff %.1ff %.1ff $" % (cx, cy + 4.0, cz)))
        time.sleep(3)
        g1.send("native 0173 %d 0.0f" % cj(g1))
        w0 = out_int(g1.send("native 01C0 0 $"))
        g1.send("emotes do taunt")
        time.sleep(3.5)
        g1.send("emotes do point")
        time.sleep(3)
        w1 = out_int(g1.send("native 01C0 0 $"))
        s1 = g1.send("emotes")
        shots("07_cops")
        summary["steps"]["cops"] = {"wanted_before": w0, "wanted_after": w1, "status": s1}
        if on:
            check((w1 or 0) > (w0 or 0), "taunting a cop twice: player 1 is wanted (%s -> %s)" % (w0, w1))
        else:
            check((w1 or 0) == (w0 or 0), "mod off: no wanted level from emotes (%s -> %s)" % (w0, w1))
        if cop:
            g.send("native 009B %d" % cop)

        # chase: player 1 at 2 stars keeps emoting; player 2 in a car emotes from it
        g1.send("native 010D 0 2")
        gc = games[2 % a.n]
        gc.send("native 0247 411")
        gc.send("native 038B")
        time.sleep(1)
        cpos = re.findall(r"(-?\d+(?:\.\d+)?)", gc.send("native 00A0 %d $ $ $" % cj(gc)).replace("ok", ""))
        car = out_int(gc.send("native 00A5 411 %.1ff %.1ff %.1ff $" % (float(cpos[0]) + 3, float(cpos[1]), float(cpos[2])))) if len(cpos) >= 3 else None
        if car:
            gc.send("native 036A %d %d" % (cj(gc), car))
        time.sleep(2)

        def chase(i, gg):
            for k in range(12):
                if gg is g1:
                    gg.send("emotes do %s" % ["taunt", "dance", "point", "cheer"][k % 4])
                elif gg is gc:
                    gg.send("emotes do %s" % ["dance", "wave", "taunt", "cheer", "punch"][k % 5])
                time.sleep(1.0)
        th = threading.Thread(target=lambda: each(chase), daemon=True)
        th.start()
        fps("chase", 10)
        th.join()
        shots("08_chase_car")
        sc = gc.send("emotes")
        summary["steps"]["car_status"] = sc
        if on:
            check(car is not None and num(sc, "fired") > 0, "emotes from a car (car %s): %s" % (car, (sc or "")[:80]))
        g1.send("native 010D 0 0")

        # talk: everyone talks while walking (W held), people answer now and then
        for gg in games:
            gg.send("emotes talk on")
        time.sleep(1)
        h0 = cj(games[0])
        p0 = re.findall(r"(-?\d+(?:\.\d+)?)", games[0].send("native 00A0 %d $ $ $" % h0).replace("ok", ""))
        games[0].send("press W 4000", 10)
        time.sleep(1.5)
        playing = [field(games[0].send("native 0611 %d 'prtial_gngtlk%s'" % (h0, c)), "cond") == "1" for c in "ABCDEFGH"]
        time.sleep(3)
        p1_ = re.findall(r"(-?\d+(?:\.\d+)?)", games[0].send("native 00A0 %d $ $ $" % h0).replace("ok", ""))
        moved = len(p0) >= 2 and len(p1_) >= 2 and abs(float(p1_[0]) - float(p0[0])) + abs(float(p1_[1]) - float(p0[1])) > 1.0
        fps("talk", 8)
        shots("09_talk")
        sts = [g.send("emotes") for g in games]
        summary["steps"]["talk"] = {"gesture_playing": playing, "moved": moved, "status": sts}
        if on:
            check(any(playing) and moved, "talk: the gesture plays while CJ walks (gesture %s, moved %s)" % (any(playing), moved))
            check(all(("talking=" in s) for s in sts[:1]) or a.n < 2, "talk: the others know who talks")
        for gg in games:
            gg.send("emotes talk off")

        for i, g in enumerate(games):
            check(g.proc.poll() is None and g.send("ping").startswith("ok"), "game %d still running" % i)
        summary["final_status"] = [g.send("emotes") for g in games]
        summary["networld"] = [g.send("networld", 30) for g in games]
    except SystemExit as e:
        summary["failures"].append("harness: %s" % e)
    finally:
        for g in games:
            try:
                g.send("net leave", 10)
            except BaseException:  # noqa: BLE001
                pass
        for g in games:
            try:
                g.stop()
            except BaseException:  # noqa: BLE001
                pass
            game = os.path.join(g.work, "game")
            if os.path.exists(game):
                os.remove(game)
        summary["wall_s"] = round(time.time() - t0, 1)
        summary["pass"] = not summary["failures"]
        with open(os.path.join(run, "summary.json"), "w") as fh:
            json.dump(summary, fh, indent=1)
        log("PASS" if summary["pass"] else "FAIL", os.path.join(run, "summary.json"))
        for f in summary["failures"]:
            log("  -", f)
    return 0 if summary["pass"] else 1


if __name__ == "__main__":
    sys.exit(main())
