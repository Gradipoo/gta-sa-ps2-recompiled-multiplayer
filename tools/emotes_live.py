#!/usr/bin/env python3
"""Emotes NPCs react to, in N hidden games on this computer (1 host + N-1 joiners), in Pershing Square (busy streets).

    python3 -I tools/emotes_live.py -n 3 [--exe build/sa] [--iso DISC] [--mod on|off] [--out DIR] [--shots]

Each game gets a fresh data folder (no saves), starts a new game, skips the intro, stands in Pershing Square 2 m from the
others; the host hosts on --net-port, the others join on 127.0.0.1. With --mod on the games run with SA_EMOTES=1 (the
setting's override); with --mod off the setting is left at its default (off) and every emote command must be refused.
Steps (each prints one line, the timings are the same with the mod on and off so the fps compare):
  anims      the game has each animation the mod plays (played on the CJ, IS_CHAR_PLAYING_ANIM)
  idle       fps, connected, nobody emoting
  spam       every player fires an emote every 0.4 s for 20 s near the people there (fps during it)
  dance      everyone dances: one beat on every screen; player 1's stick moves show everywhere; people watch and join
  crew       Raise 'em up with everyone; Crew line (the leader walks off: the next one leads); Handshake; Hype buddies with one
             walking off (left hanging)
  challenge  a person in front of the host: a dance challenge lost (gloat), then one won (a fan)
  war        two players flip off a Ballas group: a gang war at once, on both, with guns (forced), the fan fighting; then one
             player flips off a Vagos group three times: insult, fistfight, war
  cops       a cop: player 2 taunts twice: a warning, then player 2 is wanted
  chase      player 2 wanted (2 stars) keeps emoting; the last player drives a car and emotes from it
  talk       everyone talks while walking; a few people answer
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
import netview  # noqa: E402
import sa_paths  # noqa: E402

SPOT = (1479.0, -1672.0, 14.1)  # Pershing Square: away from Grove Street (the opening mission waits for its arrival there)
ANIMS = [("dance_loop", "DANCING"), ("dnce_M_a", "DANCING"), ("dnce_M_b", "DANCING"), ("dnce_M_c", "DANCING"), ("dnce_M_d", "DANCING"),
         ("dnce_M_e", "DANCING"), ("DAN_Up_A", "DANCING"), ("DAN_Down_A", "DANCING"), ("DAN_Left_A", "DANCING"), ("DAN_Right_A", "DANCING"),
         ("bd_clap", "DANCING"), ("RAP_B_Loop", "LOWRIDER"), ("hndshkca", "GANGS"), ("hndshkcb", "GANGS"), ("prtial_gngtlkA", "GANGS"),
         ("handsup", "PED"), ("wave_loop", "ON_LOOKERS"), ("riot_fuku", "RIOT"), ("fucku", "PED"), ("riot_challenge", "RIOT"),
         ("point_loop", "ON_LOOKERS"), ("Laugh_01", "RAPPING"), ("FightA_1", "PED"), ("FightA_2", "PED"), ("riot_chant", "RIOT"),
         ("riot_shout", "RIOT"), ("riot_punches", "RIOT"), ("Pointup_shout", "ON_LOOKERS"), ("lkup_loop", "ON_LOOKERS"),
         ("lkup_point", "ON_LOOKERS"), ("riot_angry", "RIOT"), ("EV_step", "PED"), ("endchat_03", "PED"), ("IDLE_chat", "PED")]
BLOCKS = ["DANCING", "RIOT", "ON_LOOKERS", "GANGS", "RAPPING", "LOWRIDER"]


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


def dancers(reply):
    """emotes status -> {player: (move, anchor ms)} for every dancer that game sees"""
    out = {}
    for m in re.finditer(r"\bdancer=(\d+):(\d+):(-?\d+):(\d+)", reply or ""):
        out[int(m.group(1))] = (int(m.group(2)), int(m.group(3)))
    return out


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
    ap.add_argument("--quick", action="store_true", help="skip the animation and spam steps (to try the new features faster)")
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
            g.settle_intro()
            time.sleep(3)
        each(boot)
        intro = [g.send("hotreload overlay", 30).split()[1:2] for g in games]
        summary["steps"]["overlays"] = intro
        if not check(all(o != ["cutscene.nm"] for o in intro), "every game left its intro cutscene (%s)" % intro):
            raise SystemExit("a game is stuck in its intro cutscene: the rest would only fail for that")
        for i, g in enumerate(games):
            g.send("trainer tp %.1f %.1f %.1f 0" % (SPOT[0] + (i % 2) * 2.0, SPOT[1] + (i // 2) * 2.0, SPOT[2]))
        time.sleep(4)
        st = games[0].send("emotes")
        check(field(st, "on") == ("1" if on else "0"), "the mod is %s: %s" % (a.mod, st[:60]))
        check(games[0].send("net host %d %s" % (a.net_port, netview.CODE), 30).startswith("ok"), "host")
        time.sleep(3)
        for i, g in enumerate(games[1:], 1):
            check(g.send("net join 127.0.0.1:%d %s" % (a.net_port, netview.CODE), 30).startswith("ok"), "game %d joins" % i)
            time.sleep(3)
        t = time.time()
        while time.time() - t < 90:
            if all(len(re.findall(r"\| player \d+ active=1", netview.status(g))) == a.n - 1 for g in games):
                break
            time.sleep(2)
        check(all(len(re.findall(r"\| player \d+ active=1", netview.status(g))) == a.n - 1 for g in games), "everyone sees everyone")
        time.sleep(12)
        shots("01_connected")

        # anims: each emote's animation exists in the game (played on the host's CJ)
        if on and not a.quick:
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

        # one-shots: every screen shows the same animation, one time (flip off and cheer have several to pick from)
        if on:
            for name in ("surrender", "flip", "point", "fake", "cheer", "wave"):
                before = [field(g.send("emotes"), "shown0") for g in games]
                games[0].send("emotes do %s" % name)
                time.sleep(3)
                after = [field(g.send("emotes"), "shown0") for g in games]
                counts = [int((x or "0:0:0").split(":")[2]) - int((y or "0:0:0").split(":")[2]) for x, y in zip(after, before)]
                picks = {(x or "").rsplit(":", 1)[0] for x in after}
                check(len(picks) == 1 and "" not in picks and all(c == 1 for c in counts), "%s: the same on every screen, once (%s)" % (name, after))
                time.sleep(2.5)

        # spam: every player, an emote every 0.4 s for 20 s
        def spam(i, g):
            for k in range(0 if a.quick else 50):
                g.send("emotes do %d" % (1 + (k + i) % 7), 10)
                time.sleep(0.4)
        th = threading.Thread(target=lambda: each(spam), daemon=True)
        th.start()
        fps("spam", 15)
        th.join()
        sts = [g.send("emotes") for g in games]
        summary["steps"]["spam_status"] = sts
        if on and a.quick:
            pass
        elif on:
            check(all(num(s, "fired") >= 40 for s in sts), "spam: every game fired its emotes (%s)" % [field(s, "fired") for s in sts])
            check(all(num(s, "heard_emotes") >= 30 * (a.n - 1) * 0.8 for s in sts),
                  "spam: every game heard the others' (%s)" % [field(s, "heard_emotes") for s in sts])
            check(sum(num(s, "reactions") for s in sts) > 0, "spam: people reacted (%s)" % [field(s, "reactions") for s in sts])
        else:
            check(all(num(s, "fired") == 0 and num(s, "heard_emotes") == 0 and num(s, "anims") == 0 for s in sts), "mod off: nothing fired, heard or played")
            check(all(g.send("emotes do dance").startswith("error") for g in games), "mod off: emotes refused")
        time.sleep(8)
        # the spam taunted any cops there: clear the wanted levels so nobody is shot at while dancing
        for g in games:
            g.send("native 010D 0 0")
        time.sleep(2)

        # ---- the freestyle dance: everyone dances, one beat; the stick changes the move on every screen ----
        x, y, z = SPOT
        for g in games:
            g.send("emotes stop")
        time.sleep(1)
        for g in games:
            g.send("emotes do dance")
            time.sleep(1.3)
        time.sleep(2)
        sts = [g.send("emotes") for g in games]
        views = [dancers(s) for s in sts]
        summary["steps"]["dance_views"] = views
        if on:
            all_seen = all(len(v) == a.n for v in views)
            check(all_seen, "dance: every game sees all %d dancing (%s)" % (a.n, [sorted(v) for v in views]))
            anchors = [v.get(i, (0, 0))[1] for v in views for i in range(a.n)]
            beats = [((t - anchors[0]) % 600) for t in anchors if t]
            spread = max(min(b, 600 - b) for b in beats) if beats else 9999
            summary["steps"]["beat_spread_ms"] = spread
            check(all_seen and spread <= 120, "dance: one beat for all, on every screen (largest offset %d ms)" % spread)
        games[0].send("emotes stick up")
        time.sleep(1.6)
        sts = [g.send("emotes") for g in games]
        moves = [dancers(s).get(0, (None, 0))[0] for s in sts]
        if on:
            check(all(m == 1 for m in moves), "dance: player 1's stick up shows on every screen (move %s)" % moves)
        games[0].send("emotes stick left")
        time.sleep(1.4)
        games[0].send("emotes key")  # a clap
        time.sleep(1.4)
        games[0].send("emotes stick off")
        ps = [peds(g.send("emotes peds", 20)) for g in games]
        shots("02_dance")
        summary["steps"]["dance_peds"] = ps
        if on:
            own = [p for lst in ps for p in lst if p["kind"] == "own"]
            crowd = [p for p in own if p["reaction"] in ("dance", "cheer", "watch", "rate", "film")]
            check(len(crowd) >= 2, "%d CJs dancing: people watch and join (%d of %d reacting)" % (a.n, len(crowd), len(own)))
            copies = {(p["owner"], p["id"]): p["reaction"] for lst in ps for p in lst if p["kind"] == "copy"}
            pairs = [(p, copies.get((p["owner"], p["id"]))) for p in own if (p["owner"], p["id"]) in copies]
            same = sum(1 for p, r in pairs if r == p["reaction"])
            summary["steps"]["mirror"] = {"own": len(own), "with_copy": len(pairs), "same": same}
            check(not pairs or same >= 0.8 * len(pairs), "the others' copies react the same (%d of %d seen elsewhere, %d the same)" % (len(pairs), len(own), same))
        fps("dance", 6)
        for g in games:
            g.send("emotes stop")
        time.sleep(3)
        if on:
            sts = [g.send("emotes") for g in games]
            check(all(not dancers(s) for s in sts), "dance: everyone stopped, on every screen")

        # ---- crew emotes ----
        g = games[0]
        for i, gg in enumerate(games):
            gg.send("trainer tp %.1f %.1f %.1f 0" % (x + (i % 3) * 1.5, y - 1.0 - (i // 3) * 1.5, z))
        time.sleep(2.5)
        g.send("emotes crew raise")
        time.sleep(0.8)
        for gg in games[1:]:
            gg.send("emotes key")
        time.sleep(5.8)
        sts = [gg.send("emotes") for gg in games]
        shots("03_raise")
        crews = [field(s, "crew") for s in sts]
        summary["steps"]["raise"] = crews
        if on:
            roster = (crews[0] or "").split(":")[-1].split(",")
            check(all(c and c.split(":")[1] == "10" for c in crews) and len(roster) == a.n,
                  "Raise 'em up: everyone joined, every screen has the crew (%s)" % crews)
        time.sleep(7)
        if on:
            check(not field(g.send("emotes"), "crew"), "Raise 'em up: over")
        # Crew line, then the leader walks off: the lowest id left takes over (3+ players)
        g.send("emotes crew line")
        time.sleep(0.8)
        for gg in games[1:]:
            gg.send("emotes key")
        time.sleep(5.6)
        g.send("emotes stick right")
        time.sleep(2)
        shots("04_crewline")
        line_st = [gg.send("emotes") for gg in games]
        summary["steps"]["crew_line_status"] = line_st
        line = [field(st, "crew") for st in line_st]
        g.send("emotes stick off")
        summary["steps"]["crew_line"] = line
        if on:
            check(all(c and c.split(":")[1] == "11" for c in line), "Crew line: on every screen (%s)" % line)
            check(all(0 in dancers(gg.send("emotes")) for gg in games), "Crew line: the leader dances on every screen")
        if a.n >= 3:
            g.send("emotes stop")
            time.sleep(1.5)
            after = [field(gg.send("emotes"), "crew") for gg in games[1:]]
            summary["steps"]["crew_line_after"] = after
            if on:
                check(all(c and c.split(":")[3] == "1" for c in after), "Crew line: the leader left, player 2 leads (%s)" % after)
        time.sleep(9)
        for gg in games:
            gg.send("emotes stop")
        # Handshake, then one walks off mid-shake: the other is left hanging
        g1 = games[1]
        g.send("trainer tp %.1f %.1f %.1f 0" % (x, y, z))
        g1.send("trainer tp %.1f %.1f %.1f 180" % (x, y + 1.2, z))
        time.sleep(2.5)
        g.send("native 0173 %d 0.0f" % cj(g))
        g1.send("native 0173 %d 180.0f" % cj(g1))
        time.sleep(0.5)
        g.send("emotes crew shake")
        time.sleep(0.8)
        g1.send("emotes key")
        time.sleep(1.4)
        shake_st = [gg.send("emotes") for gg in games]
        summary["steps"]["handshake_status"] = shake_st
        shake = [field(st, "crew") for st in shake_st]
        shots("05_handshake")
        summary["steps"]["handshake"] = shake
        if on:
            check(all(c and c.split(":")[1] == "13" for c in shake), "Handshake: a pair on every screen (%s)" % shake)
        time.sleep(4)
        g.send("emotes crew hype")
        time.sleep(0.8)
        g1.send("emotes key")
        time.sleep(5.8)
        g1.send("emotes stop")
        time.sleep(1.5)
        hang = [num(gg.send("emotes"), "hanging") for gg in games]
        summary["steps"]["hanging"] = hang
        if on:
            check(all(h >= 1 for h in hang), "Hype buddies: one walks off, the other is left hanging on every screen (%s)" % hang)
        time.sleep(3)
        for gg in games:
            gg.send("emotes stop")

        # ---- a dance challenge: a person in front of the host; perfect copies win a fan, missed copies a gloat ----
        def spawn(gg, ptype, model, px, py):
            gg.send("native 0247 %d" % model)
            gg.send("native 038B")
            return out_int(gg.send("native 009A %d %d %.1ff %.1ff %.1ff $" % (ptype, model, px, py, z)))
        for i, gg in enumerate(games):
            gg.send("trainer tp %.1f %.1f %.1f 0" % (x + i * 6.0, y, z))
        time.sleep(2.5)
        results = {}
        fan_handle = None
        for label, copy in (("miss", "miss"), ("win", "perfect")):
            person = spawn(g, 21, 105, x, y + 2.5)  # a bum (ped type 21): always takes the challenge
            time.sleep(1.5)
            g.send("native 0173 %d 0.0f" % cj(g))
            g.send("emotes copy %s" % copy)
            g.send("emotes do dance")
            time.sleep(3.2)
            g.send("emotes key")  # the prompt: challenge them
            time.sleep(4)
            mid = [field(gg.send("emotes"), "challenge") for gg in games]
            views = [(num(gg.send("emotes"), "stage"), num(gg.send("emotes"), "view")) for gg in games]
            t = time.time()
            while time.time() - t < 75 and num(g.send("emotes"), "chal_results") < (1 if label == "miss" else 2):
                time.sleep(1)
            st = g.send("emotes")
            hp = peds(g.send("emotes peds", 20))
            mine = [p for p in hp if person is not None and int(p["handle"], 16) == person]
            results[label] = {"person": person, "mid": mid, "status": st, "person_reaction": mine}
            shots("06_challenge_" + label)
            if on:
                check(all(m for m in mid), "challenge (%s): running on every screen (%s)" % (label, mid))
                check(views[0] == (1, 1) and not any(v[0] or v[1] for v in views[1:]), "challenge (%s): camera and arrows for the dancer only (%s)" % (label, views))
                want = "gloat" if label == "miss" else "fan"
                check(any(p["reaction"] == want for p in mine), "challenge (%s): the person %ss (%s)" % (label, want, [p["reaction"] for p in mine]))
            g.send("emotes stop")
            g.send("emotes copy off")
            if label == "miss" and person:
                g.send("native 009B %d" % person)
            else:
                fan_handle = person
            time.sleep(2)
        summary["steps"]["challenge"] = results
        if on:
            check(num(results["win"]["status"], "chal_wins") >= 1, "challenge: the perfect copier won (%s)" % field(results["win"]["status"], "chal_wins"))

        # ---- gang war: a Ballas group in front of players 1 and 2; one flip-off each within 4 s; guns forced on ----
        for gg in games:  # a CJ already down (a stray fight on a slow game) would let its fan go before the war
            gg.send("native 0223 %d 100" % cj(gg))
        for i, gg in enumerate(games):
            gg.send("trainer tp %.1f %.1f %.1f 0" % (x + i * 1.5, y, z))
        time.sleep(2.5)
        # 1.5 m further left than before: the right-hand spot put a member on a map object (model 4186) he fell 12 m from
        group = [spawn(g, 7, 102, x - 3.0 + k * 1.5, y + 6.0 + (k % 2)) for k in range(3)]
        summary["steps"]["war_spawned"] = group
        time.sleep(2)
        for gg in games[:2]:
            gg.send("native 0173 %d 0.0f" % cj(gg))
        time.sleep(0.5)
        g.send("emotes guns on")
        games[0].send("emotes do flip")
        time.sleep(1.5)
        games[1].send("emotes do flip")

        # the war is looked at several times for up to 3 s (the Ballas shoot the fan, people fall): the first moment it is all there
        def war_ready(ws):
            w0 = (ws[0] or "").split(":")
            if len(w0) < 9 or int(w0[4]) < 3 or w0[3] != "1" or int(w0[5]) < 1:
                return False
            return all(w and int(w.split(":")[7]) >= 1 and int(w.split(":")[6]) >= 1 for w in ws[1:])

        deadline = time.time() + 3.0
        while True:
            time.sleep(0.2)
            sts = [gg.send("emotes") for gg in games]
            wars = [field(s, "war") for s in sts]
            if all(wars) and war_ready(wars) or time.time() >= deadline:
                break
        wts = [field(s, "wt") for s in sts]
        shots("07_war")
        summary["steps"]["war"] = {"wars": wars, "targets": wts}
        if on:
            check(all(wars), "gang war: on every screen (%s)" % wars)
            w0 = (wars[0] or "0:0:0:0:0:0:0:0").split(":")
            check(len(w0) >= 9 and int(w0[4]) >= 3 and w0[3] == "1", "gang war: the group is in it, with guns (%s)" % wars[0])
            targets = set(t.split(">")[1].rstrip("f") for t in (wts[0] or "").split(",") if ">" in t)
            check({"0", "1"} <= targets, "gang war: the members go after both CJs (%s)" % wts[0])
            check(any(":" in (w or "") and int(w.split(":")[5]) >= 1 for w in wars[:1]), "gang war: the fan fights beside its CJ (%s)" % wars[0])
            check(all(int(w.split(":")[7]) >= 1 for w in wars[1:] if w), "gang war: the others hold their copies in the fight (%s)" % wars[1:])
            check(all(int(w.split(":")[6]) >= 1 for w in wars if w), "gang war: pistols on every screen (%s)" % wars)
        fps("war", 8)
        g.send("emotes warend")
        time.sleep(2)
        sts = [gg.send("emotes") for gg in games]
        summary["steps"]["war_end"] = sts
        if on:
            check(all(not field(s, "war") and field(s, "war_score") for s in sts), "gang war: over on every screen, with a score (%s)" % [field(s, "war_score") for s in sts])
        g.send("emotes guns auto")
        for h in group + [fan_handle]:
            if h:
                g.send("native 009B %d" % h)
        time.sleep(2)
        # escalation: one CJ flips off a Vagos group three times (an insult, a fistfight, a war). Without the streets' people: a cop who saw
        # the same three took the CJ to the police station before the war began
        for gg in games:
            gg.send("native 03DE 0.0f")  # SET_PED_DENSITY_MULTIPLIER
            gg.send("native 042B %.1ff %.1ff %.1ff %.1ff %.1ff %.1ff" % (x - 60, y - 60, z - 5, x + 60, y + 60, z + 10))  # CLEAR_AREA_OF_CHARS
        time.sleep(1)
        group = [spawn(g, 9, 108, x - 1.0 + k * 1.5, y + 6.0) for k in range(3)]
        time.sleep(2)
        steps = []
        for k in range(3):
            g.send("native 0173 %d 0.0f" % cj(g))
            g.send("emotes do flip")
            time.sleep(2.5)
            hp = peds(g.send("emotes peds", 20))
            mine = sorted(set(p["reaction"] for p in hp if group and int(p["handle"], 16) in group))
            steps.append({"reactions": mine, "war": field(g.send("emotes"), "war")})
            time.sleep(3)
        summary["steps"]["escalation"] = steps
        if on:
            check("insult" in steps[0]["reactions"] and not steps[0]["war"], "flip-off 1 at a group: insults (%s)" % steps[0])
            check("brawl" in steps[1]["reactions"] and not steps[1]["war"], "flip-off 2: a fistfight (%s)" % steps[1])
            check(bool(steps[2]["war"]), "flip-off 3: war (%s)" % steps[2])
        g.send("emotes warend")
        time.sleep(1)
        for h in group:
            if h:
                g.send("native 009B %d" % h)
        time.sleep(2)
        for gg in games:
            gg.send("native 03DE 1.0f")
        # cops: a cop next to player 1; two taunts within 30 s: warning, then wanted
        g1 = games[1]
        g.send("native 0247 280")
        g.send("native 038B")
        p1 = g1.send("native 00A0 %d $ $ $" % cj(g1))
        xyz = [float(v) for v in re.findall(r"(-?\d+\.?\d*)\(0x", p1)][:3] if "0x" in p1 else []
        m = re.findall(r"(-?\d+(?:\.\d+)?)", p1.replace("ok", ""))
        cx, cy, cz = (float(m[0]), float(m[1]), float(m[2])) if len(m) >= 3 else (x + 2, y, z)
        cop = out_int(g.send("native 009A 6 280 %.1ff %.1ff %.1ff $" % (cx, cy + 2.5, cz)))
        time.sleep(3)
        g1.send("native 0173 %d 0.0f" % cj(g1))
        time.sleep(0.6)  # (a slow game turns the CJ a few frames later; the emote reads the heading)
        w0 = out_int(g1.send("native 01C0 0 $"))
        g1.send("emotes do taunt")
        time.sleep(3.5)
        w1 = w0
        for k in range(2):  # the second provocation is the chase; one more in case a passer-by took the first
            g1.send("native 0173 %d 0.0f" % cj(g1))
            time.sleep(0.6)
            g1.send("emotes do point")
            time.sleep(3.5)
            w1 = out_int(g1.send("native 01C0 0 $"))
            if (w1 or 0) > (w0 or 0):
                break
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
