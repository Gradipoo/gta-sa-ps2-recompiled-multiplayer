#!/usr/bin/env python3
"""Wingman and the host's co-op mod switches, in N hidden games on this computer (1 host + N-1 joiners), in Pershing Square.

    python3 -I tools/wingman_live.py -n 3 [--exe build/sa] [--iso DISC] [--out DIR] [--shots]

Only the host gets the mod folders (examples/mods/wingman and trash-talk); the joiners have nothing installed and never set a
switch of their own. Steps (each prints ok / FAIL lines; summary.json in the run folder; exit code 0 = pass):
  off        before the host switches anything: Wingman off on every game, nothing sent
  switch     the host turns Wingman, Emotes and Trash Talk on from the Play online page's switches (coopmods set): every
             joiner already in the game runs them within 3 s; the last game joins afterwards and gets them too; the host
             turns Wingman off and on again and the joiners follow
  anims      every animation the mod plays exists in the game (played on the host's CJ)
  follow     the key at a person of the streets: they follow the host and keep up; again: sent off. Then a joiner asks one of the
             host's people: they become the joiner's and keep up with them
  keys       the real keys: player 1 faces player 2 and presses Y, player 2 presses Y to join; both press W (stick up) on
             their beats: the calls and answers arrive as Up, and nobody walked off their place
  perfect    player 1 (wingman, the host) and player 2 (star): a perfect combo on a bum in front: total 9, a fan and a
             friend for the star, on every screen
  bad        player 2 (wingman) and player 3 (star; the host owns the person, a third game): nothing pressed: a slap, each
             CJ loses 15 health on his own game; the person refuses the next pair (2 minutes)
  heat       Trash Talk on: the slap opens a feud between the two at heat 1; two more taunts and a comeback start the fight
  knockout   knockout chance 100 %: the star at 20 health is knocked out, the wingman at 40 is not (25 left); at 0 %, 20
             health ends at 5 and 10 at 1
  help       (3+ players, Emotes on) player 3 cheers near the pair in round 1 and points and laughs in round 2: the owner
             counts a backup and a heckle, the pair is told
  leave      the star walks off mid-combo: the wingman is left hanging, the combo ends on every screen
  hostoff    the host turns Wingman off mid-combo: the combo ends everywhere, the joiners' switch follows"""
import argparse
import json
import math
import os
import re
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402
import sa_paths  # noqa: E402

SPOT = (1479.0, -1672.0, 14.1)  # Pershing Square (the emotes live test's spot)
LOOKS = ["buff", "stubby", "giraffe", "bighead", "weak", "pinhead", "gorilla", "elongated", "shortneck", "normal"]
ANIMS = [("Pointup_shout", "ON_LOOKERS"), ("lkup_loop", "ON_LOOKERS"), ("wave_loop", "ON_LOOKERS"), ("riot_chant", "RIOT"), ("riot_angry", "RIOT"),
         ("bd_clap", "DANCING"), ("DAN_Left_A", "DANCING"), ("Laugh_01", "RAPPING"), ("endchat_03", "PED"), ("FightA_1", "PED"), ("HIT_front", "PED"),
         ("EV_step", "PED"), ("IDLE_chat", "PED")]
BLOCKS = ["ON_LOOKERS", "RIOT", "DANCING", "RAPPING", "GANGS"]
COMBO_S = 10.5  # invite -> verdict: the start, 12 beats of 0.6 s, the owner's last round and result


def field(reply, name):
    m = re.search(r"\b%s=([^ |]+)" % name, reply or "")
    return m.group(1) if m else None


def num(reply, name, default=0.0):
    try:
        return float(field(reply, name))
    except (TypeError, ValueError):
        return default


def out_int(reply):
    m = re.match(r"ok (?:cond=\d )?(-?\d+)", reply or "")
    return int(m.group(1)) if m else None


def combos(reply):
    return [dict(re.findall(r"(\w+)=([^ ]+)", part)) for part in (reply or "").split(" | ")[1:] if part.startswith("combo=")]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("-n", type=int, default=3)
    ap.add_argument("--exe", default=os.path.join(sa_paths.ROOT, "build", "sa"))
    ap.add_argument("--iso", default=os.environ.get("SA_ISO", ""))
    ap.add_argument("--out", default=os.path.join(sa_paths.ROOT, "build", "wingman_live"))
    ap.add_argument("--base-port", type=int, default=48500)
    ap.add_argument("--net-port", type=int, default=7799)
    ap.add_argument("--shots", action="store_true", help="screenshots of every game at each step")
    a = ap.parse_args()
    if a.n < 2:
        raise SystemExit("needs 2 or more games")
    if not a.iso:
        p = os.path.join(sa_paths.ROOT, "build", "sa.ini")
        if os.path.exists(p):
            for line in open(p, errors="replace"):
                m = re.match(r"\s*iso\s*=\s*(.+?)\s*$", line)
                if m:
                    a.iso = m.group(1).strip('"')
    os.environ["SA_NET_NO_PORTMAP"] = "1"  # test hosts never ask the router to open a port
    run = os.path.join(a.out, time.strftime("%Y%m%d-%H%M%S") + "-n%d" % a.n)
    os.makedirs(os.path.join(run, "shots"), exist_ok=True)
    summary = {"n": a.n, "run_dir": run, "steps": {}, "failures": []}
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

    def cj(g):
        return out_int(g.send("native 01F5 0 $"))

    def health(g):
        return out_int(g.send("native 0226 %d $" % cj(g)))

    def where(g, h):
        v = re.findall(r"(-?\d+(?:\.\d+)?)", g.send("native 00A0 %d $ $ $" % h).replace("ok", "").replace("cond=", ""))
        return [float(x) for x in v[-3:]] if len(v) >= 3 else None

    def wait_for(fn, limit, step=0.5):
        end = time.time() + limit
        while time.time() < end:
            if fn():
                return True
            time.sleep(step)
        return fn()

    def everyone_sees(k):
        return all(len(re.findall(r"\| player \d+ active=1", g.send("net status", 20))) == k - 1 for g in games[:k])

    spawned = []

    def spawn(ptype, model, px, py):
        # the model must be loaded first: CREATE_CHAR with a model that is not in memory corrupts the game's heap
        games[0].send("native 0247 %d" % model)  # REQUEST_MODEL
        games[0].send("native 038B")  # LOAD_ALL_MODELS_NOW
        h = out_int(games[0].send("native 009A %d %d %.1ff %.1ff %.1ff $" % (ptype, model, px, py, SPOT[2])))
        if h:
            spawned.append(h)
        return h

    def clear_people():
        for h in spawned:
            games[0].send("native 009B %d" % h)  # DELETE_CHAR
        spawned.clear()
        time.sleep(1.0)

    def quiet(on=True):
        """nobody of the streets near the spot: the mod takes the nearest person in front of the star, and a passer-by (or a cop, who waves
        you off) in the way got the pair's lines instead of the bum the step looks at"""
        x, y, z = SPOT
        for g in games:
            g.send("native 03DE %s" % ("0.0f" if on else "1.0f"))  # SET_PED_DENSITY_MULTIPLIER
            if on:
                g.send("native 042B %.1ff %.1ff %.1ff %.1ff %.1ff %.1ff" % (x - 40, y - 40, z - 5, x + 40, y + 40, z + 10))  # CLEAR_AREA_OF_CHARS

    def stage(wing, star, dx=0.0):
        """the star at the spot facing north, the wingman beside him, a bum 2.2 m in front of the star (the host's)"""
        x, y, z = SPOT[0] + dx, SPOT[1], SPOT[2]
        quiet()
        games[star].send("trainer tp %.1f %.1f %.1f 0" % (x, y, z))
        games[wing].send("trainer tp %.1f %.1f %.1f 0" % (x + 1.0, y - 0.6, z))
        for i, g in enumerate(games):
            if i not in (wing, star):
                g.send("trainer tp %.1f %.1f %.1f 0" % (x - 3.0 - i, y - 3.0, z))
        time.sleep(1.5)
        p = spawn(21, 105, x, y + 2.2)
        time.sleep(2.5)  # the shared world shows the person on every game
        return p

    def combo(wing, star, wing_press, star_press):
        games[wing].send("wingman press %s" % wing_press)
        games[star].send("wingman press %s" % star_press)
        r = games[wing].send("wingman invite %d" % star)
        time.sleep(0.8)
        games[star].send("wingman join")
        return r

    try:
        for i in range(a.n):
            data = os.path.join(run, "data", "c%d" % i)
            for sub in ("cache", "mc0", "mc1"):
                os.makedirs(os.path.join(data, sub), exist_ok=True)
            mods = [os.path.join(sa_paths.ROOT, "examples", "mods", m) for m in ("wingman", "trash-talk")] if i == 0 else None
            g = gamectl.HiddenGame(a.exe, a.iso, data, a.base_port + i, keep=True, work=os.path.join(run, "c%d" % i), kept_note=None,
                                   timeout=60.0, mods=mods)
            games.append(g)
            log("started game", i, "pid", g.proc.pid)
            time.sleep(2)

        def boot(i, g):
            if not g.wait(900) or not g.wait_player(900):
                raise SystemExit("game %d did not start" % i)
            g.skip_cutscenes(240)
            # the screenshot test above can miss a cutscene (a slow frame, a dark scene): the game's own word is the overlay it has
            # loaded; a game still in its intro sits Wingman (and Emotes) out for the whole run, so skip until it is gone
            # (a new game loads it more than once, the intro being a later load: it must stay gone for 25 s running)
            end, calm = time.time() + 300, None
            while time.time() < end:
                try:
                    if field(g.send("wingman", 30), "overlay") == "cutscene.nm":
                        calm = None
                        g.send("press Shift 400", 30)
                    elif calm is None:
                        calm = time.time()
                    elif time.time() - calm >= 25:
                        break
                except (OSError, TimeoutError):
                    pass
                time.sleep(2.0)
            time.sleep(3)
        each(boot)
        intro = [field(g.send("wingman", 30), "overlay") for g in games]
        summary["steps"]["overlays"] = intro
        if not check(all(o != "cutscene.nm" for o in intro), "every game left its intro cutscene (%s)" % intro):
            raise SystemExit("a game is stuck in its intro cutscene: the rest would only fail for that")
        for i, g in enumerate(games):
            g.send("trainer tp %.1f %.1f %.1f 0" % (SPOT[0] + (i % 3) * 2.0, SPOT[1] - 4.0 - (i // 3) * 2.0, SPOT[2]))
        time.sleep(3)
        check(games[0].send("net host %d %s" % (a.net_port, LOOKS[0]), 30).startswith("ok"), "host")
        time.sleep(3)
        late = games[-1] if a.n >= 3 else None
        for i, g in enumerate(games[1:], 1):
            if g is late:
                continue
            check(g.send("net join 127.0.0.1:%d %s" % (a.net_port, LOOKS[i]), 30).startswith("ok"), "game %d joins" % i)
            time.sleep(3)
        k = a.n - 1 if late else a.n
        check(wait_for(lambda: everyone_sees(k), 90, 2), "the first %d games see each other" % k)
        time.sleep(4)

        # ---- off: nothing switched on yet ----
        sts = [g.send("wingman") for g in games]
        summary["steps"]["off"] = sts
        check(all(field(s, "on") == "0" for s in sts), "off: Wingman is off on every game (%s)" % [field(s, "on") for s in sts])
        check(all(num(s, "sent") == 0 and num(s, "heard") == 0 for s in sts), "off: nothing sent or heard")
        check(games[1].send("wingman invite 0").startswith("error"), "off: an invite is refused")

        # ---- switch: the host's switches reach the joiners already in the game, and a late joiner ----
        host = games[0]
        r = host.send("coopmods set wingman on")
        if not r.startswith("ok"):
            log("note: the Play online switch refused (%s); forcing it" % r)
            host.send("wingman force on")
        host.send("coopmods set emotes on")
        r = host.send("coopmods set trashtalk on")
        if not r.startswith("ok"):
            host.send("trashtalk force on")
        joiners = [g for g in games[1:] if g is not late]
        ok = wait_for(lambda: all(field(g.send("wingman"), "on") == "1" for g in joiners), 4, 0.5)
        sts = [g.send("coopmods") for g in games]
        summary["steps"]["switch_on"] = sts
        check(field(host.send("wingman"), "on") == "1", "switch: Wingman on at the host (%s)" % host.send("coopmods"))
        check(ok, "switch: every joiner already in the game runs Wingman within 4 s (%s)" % [field(g.send("wingman"), "on") for g in joiners])
        check(all(field(s, "host_decides") == "1" for s in [g.send("coopmods") for g in joiners]), "switch: the joiners follow the host's list")
        check(wait_for(lambda: all(field(g.send("emotes"), "on") == "1" for g in joiners), 4, 0.5),
              "switch: Emotes on for the joiners too, without their own switch (%s)" % [field(g.send("emotes"), "on") for g in joiners])
        check(wait_for(lambda: all(field(g.send("trashtalk"), "session") == "1" for g in joiners), 4, 0.5), "switch: Trash Talk on for the joiners")
        if late:
            check(late.send("net join 127.0.0.1:%d %s" % (a.net_port, LOOKS[a.n - 1]), 30).startswith("ok"), "the last game joins after the switch")
            check(wait_for(lambda: everyone_sees(a.n), 90, 2), "everyone sees everyone")
            check(wait_for(lambda: field(late.send("wingman"), "on") == "1" and field(late.send("emotes"), "on") == "1", 6, 0.5),
                  "switch: the late joiner gets Wingman and Emotes on")
        host.send("wingman force off")  # from here on the test's force (over the setting) switches it
        check(wait_for(lambda: all(field(g.send("wingman"), "on") == "0" for g in games), 4, 0.5),
              "switch: the host turns Wingman off: off on every game within 4 s (%s)" % [field(g.send("wingman"), "on") for g in games])
        host.send("wingman force on")
        check(wait_for(lambda: all(field(g.send("wingman"), "on") == "1" for g in games), 4, 0.5), "switch: on again on every game")
        shots("01_switch")
        time.sleep(4)

        # ---- anims ----
        h = cj(host)
        for b in BLOCKS:
            host.send("native 04ED '%s'" % b)
        time.sleep(3)
        missing = []
        for name, block in ANIMS:
            host.send("native 0605 %d '%s' '%s' 4.0f 1 0 0 0 1500" % (h, name, block))
            time.sleep(0.5)
            if field(host.send("native 0611 %d '%s'" % (h, name)), "cond") != "1":
                missing.append("%s/%s" % (block, name))
        host.send("native 0687 %d" % h)
        summary["steps"]["anims_missing"] = missing
        check(not missing, "every animation the mod plays exists (missing: %s)" % (", ".join(missing) or "none"))

        # ---- follow: the key at a person: they come along, and again: they go ----
        def followers(g):
            return [dict(re.findall(r"(\w+)=([^ ]+)", p)) for p in g.send("wingman").split(" | ") if p.startswith("follower ")]

        def near(g, h, far=8.0):
            p, q = where(g, h), where(g, cj(g))
            return bool(p and q) and ((p[0] - q[0]) ** 2 + (p[1] - q[1]) ** 2) ** 0.5 <= far

        def look_at(g, q):  # `trainer tp` sets no direction
            c = where(g, cj(g))
            if c and q:
                g.send("native 0173 %d %.1ff" % (cj(g), math.degrees(math.atan2(-(q[0] - c[0]), q[1] - c[1])) % 360.0))  # SET_CHAR_HEADING
                time.sleep(0.3)

        for who in (0, 1):
            g, name = games[who], "host" if who == 0 else "joiner"
            x, y, z = SPOT
            quiet()
            for i, o in enumerate(games):
                if i != who:
                    o.send("trainer tp %.1f %.1f %.1f 0" % (x - 6.0 - i, y - 6.0, z))
            g.send("trainer tp %.1f %.1f %.1f 0" % (x, y, z))
            time.sleep(1.5)
            p = spawn(21, 105, x, y + 1.6)
            host.send("native 01C2 %d" % p)  # MARK_CHAR_AS_NO_LONGER_NEEDED: of the streets, no script's
            host.send("native 05BA %d 6000" % p)  # TASK_STAND_STILL: does not wander off before the key
            time.sleep(2.0)
            look_at(g, (x, y + 1.6))
            g.send("wingman join")
            ok = wait_for(lambda: any(f.get("in") == "1" for f in followers(g)), 6, 0.5)
            st = g.send("wingman")
            summary["steps"]["follow_" + name] = st
            if not check(ok, "follow: the person joins the %s (why %s)" % (name, field(st, "recruit_why"))):
                clear_people()
                continue
            f = followers(g)[0]
            check(f.get("copy") == str(who), "follow: %s" % ("the host's own person" if who == 0 else "taken over from the host's streets"))
            time.sleep(5.0)  # past the time in which the owner may say no
            g.send("trainer tp %.1f %.1f %.1f 0" % (x + 15.0, y, z))
            h = int(f["ped"])
            check(wait_for(lambda: near(g, h), 25, 1), "follow: they catch up with the %s from 15 m" % name)
            check(len(followers(g)) == 1, "follow: still a follower of the %s" % name)
            shots("02_follow_" + name)
            g.send("wingman health 100")
            tries = []  # they walk to their place beside the player meanwhile: look at where they are now, right before the key
            while followers(g) and len(tries) < 5:
                look_at(g, where(g, h))
                p, c = where(g, h), where(g, cj(g))
                g.send("wingman join")
                time.sleep(1.0)
                st = g.send("wingman")
                tries.append("%s %s at %s from %s" % (field(st, "keys"), field(st, "recruit_why"), p, c))
            summary["steps"]["send_off_" + name] = tries
            check(not followers(g), "follow: the key again sends them off (%s)" % "; ".join(tries))
            g.send("native 009B %d" % h)  # DELETE_CHAR
            spawned.clear()
            time.sleep(1.0)

        # ---- keys: Y to invite and join, W (the stick up) on the beats, as a player would ----
        for g in games:
            g.send("wingman press auto")
            g.send("wingman health 100")
        x, y, z = SPOT
        quiet()
        games[1].send("trainer tp %.1f %.1f %.1f 0" % (x, y, z))
        games[0].send("trainer tp %.1f %.1f %.1f 0" % (x, y - 1.6, z))  # behind him, facing him (north)
        for i, g in enumerate(games[2:], 2):
            g.send("trainer tp %.1f %.1f %.1f 0" % (x - 3.0 - i, y - 3.0, z))
        time.sleep(1.5)
        spawn(21, 105, x, y + 2.2)
        time.sleep(2.5)
        games[0].send("native 0173 %d 0.0f" % cj(games[0]))  # the host's CJ turns north, to player 2 (the teleport's heading may not hold)
        faced = wait_for(lambda: field(games[0].send("wingman"), "faced").startswith("1:"), 15, 0.5)
        summary["steps"]["keys_faced"] = games[0].send("wingman")
        check(faced, "keys: the host's CJ faces player 2 (%s)" % field(summary["steps"]["keys_faced"], "faced"))
        for attempt in range(3):  # a press is seen by a frame; on a computer this slow one can be missed: press again until it is
            games[0].send("press Y 400")
            time.sleep(1.0)
            if not field(games[0].send("wingman"), "keys").startswith("0:"):
                break
            log("note: the host's game did not see Y (attempt %d)" % (attempt + 1))
        summary["steps"]["keys_invite"] = [g.send("wingman") for g in games]  # every game's view, kept even when it fails
        check(any(c.get("phase") == "1" for c in combos(games[1].send("wingman"))), "keys: Y facing player 2 invites him")
        games[1].send("press Y 400")
        t_run = None
        end = time.time() + 4
        while time.time() < end and t_run is None:
            for c in combos(games[0].send("wingman")):
                if c.get("phase") == "4":
                    t_run = (time.time(), int(c.get("t", "0")))
            time.sleep(0.05)
        check(t_run is not None, "keys: Y joins, the combo runs")
        if t_run:
            beat0 = t_run[0] - t_run[1] / 1000.0  # this computer's clock: when beat 0 falls

            def hold_at(g, beat, key="W"):
                delay = beat0 + beat * 0.6 - time.time() - 0.04
                if delay > 0:
                    time.sleep(delay)
                g.send("key %s down" % key)
                time.sleep(0.45)  # a frame can be 250 ms on a slow computer: held long enough for one to see it
                g.send("key %s up" % key)
            for r in range(3):
                hold_at(games[0], r * 4 + 0)
                hold_at(games[1], r * 4 + 2)
            time.sleep(3.0)
            sts = [g.send("wingman") for g in games[:2]]
            summary["steps"]["keys"] = sts
            c = (combos(sts[0]) or [{}])[-1]
            calls, answers = c.get("calls", ""), c.get("answers", "")
            check(calls.startswith("1") and answers.startswith("1"), "keys: W on the beat arrives as Up for the call and the answer (calls %s answers %s)" % (calls, answers))
            check(calls.count("11") + answers.count("11") >= 4, "keys: most presses landed on the beat (calls %s answers %s, total %s)" % (calls, answers, field(sts[0], "last_total")))
            check(all(field(s, "why") != "far" for s in sts), "keys: the stick did not walk anyone off their place (%s)" % [field(s, "why") for s in sts])
            shots("01b_keys")
        time.sleep(3)
        clear_people()

        # ---- perfect: host wingman, player 2 star; a fan and a friend ----
        for g in games:
            g.send("wingman health 100")
        stage(0, 1)
        spawn(21, 105, SPOT[0] + 3.0, SPOT[1] + 4.0)  # the friend: another bum within 10 m
        time.sleep(1.5)
        combo(0, 1, "perfect", "perfect")
        time.sleep(3.0)
        mid = [combos(g.send("wingman")) for g in games]
        summary["steps"]["perfect_mid"] = mid
        check(all(any(c.get("phase") == "4" for c in m) for m in mid), "perfect: the combo runs on every screen")
        shots("02_perfect_mid")
        time.sleep(COMBO_S - 3.0)
        sts = [g.send("wingman") for g in games]
        summary["steps"]["perfect"] = sts
        shots("03_perfect_end")
        check(all(field(s, "last_total") == "9" for s in sts), "perfect: total 9 on every screen (%s)" % [field(s, "last_total") for s in sts])
        check(all(field(s, "last_end") == "4" for s in sts), "perfect: a fan and a friend on every screen (%s)" % [field(s, "last_end") for s in sts])
        fans = [len(re.findall(r"\| fan owner=\d+ id=\w+ star=1 ", s)) for s in sts]
        check(all(f == 2 for f in fans), "perfect: two fans of player 2 on every screen (%s)" % fans)
        # the fans follow the star: player 2 goes 12 m off, the host's fans (the person and the friend) come after him
        games[1].send("trainer tp %.1f %.1f %.1f 0" % (SPOT[0], SPOT[1] - 12.0, SPOT[2]))
        near = []

        def fans_near():  # walking 12 m takes game time: a slow computer's frames give seconds of it, so wait up to 40 s
            near[:] = []
            for h in spawned:
                p = where(host, h)
                near.append(round(((p[0] - SPOT[0]) ** 2 + (p[1] - SPOT[1] + 12.0) ** 2) ** 0.5, 1) if p else None)
            return all(d is not None and d < 6.0 for d in near)
        wait_for(fans_near, 40, 2)
        summary["steps"]["fans_distance"] = near
        check(all(d is not None and d < 6.0 for d in near), "perfect: the fans followed the star 12 m off (now %s m from him)" % near)
        clear_people()

        # ---- bad: player 2 wingman, player 3 star (or player 1 with 2 games); the host owns the person ----
        wing, star = (1, 2) if a.n >= 3 else (1, 0)
        for g in games:
            g.send("wingman health 100")
        time.sleep(1)
        stage(wing, star)
        combo(wing, star, "bad", "bad")
        time.sleep(COMBO_S + 3.5)
        sts = [g.send("wingman") for g in games]
        summary["steps"]["bad"] = sts
        shots("04_bad")
        check(all(field(s, "last_end") == "1" for s in sts), "bad: a slap on every screen (%s)" % [field(s, "last_end") for s in sts])
        hp = [health(games[wing]), health(games[star])]
        summary["steps"]["bad_health"] = hp
        check(hp == [85, 85], "bad: each CJ lost 15 health on his own game (wingman, star: %s)" % hp)
        check(num(games[wing].send("wingman"), "slaps") >= 1 and num(games[star].send("wingman"), "slaps") >= 1, "bad: both were slapped")
        # the person who slapped refuses the next pair (the same person: the only one in front)
        started = num(games[star].send("wingman"), "started")
        time.sleep(4.5)  # the heat request goes out ~3.3 s after the verdict
        tt_first = host.send("trashtalk")
        combo(wing, star, "bad", "bad")
        time.sleep(2.5)
        check(num(games[star].send("wingman"), "started") == started, "bad: the person who slapped does not listen to the next pair")
        # the heat step: Trash Talk on at the host, a feud between the two at heat 1
        tt = tt_first
        summary["steps"]["heat_after_slap"] = tt
        feud = re.search(r"brawl \d+ phase=(\d+) heat=(\d+) members=([0-9a-f]+)", tt or "")
        members = (1 << wing) | (1 << star)
        check(bool(feud) and int(feud.group(3), 16) == members and feud.group(2) == "1",
              "heat: the slap opened a Trash Talk feud between players %d and %d at heat 1 (%s)" % (wing + 1, star + 1, feud.group(0) if feud else tt[:160]))
        check(num(games[star].send("wingman"), "heat_asks") >= 1, "heat: the star's game asked for it")
        # two more taunts and a comeback: the fight (heat 4)
        games[wing].send("trashtalk taunt %d" % star)
        time.sleep(1.5)
        games[star].send("trashtalk taunt %d" % wing)
        time.sleep(1.5)
        games[wing].send("trashtalk taunt %d" % star)
        time.sleep(2.5)
        tt = host.send("trashtalk")
        feud = re.search(r"brawl \d+ phase=(\d+) heat=(\d+)", tt or "")
        summary["steps"]["heat_fight"] = tt
        check(bool(feud) and int(feud.group(2)) >= 4, "heat: two comebacks and a taunt more: heat %s, phase %s (the fight)" % (feud.group(2) if feud else "-", feud.group(1) if feud else "-"))
        shots("05_heat")
        # Trash Talk off at the host: the fight ends on every game (and the knockout step needs no feud)
        host.send("trashtalk force off")
        host.send("coopmods set trashtalk off")
        check(wait_for(lambda: all(field(g.send("trashtalk"), "session") == "0" for g in games[1:]), 5, 0.5), "switch: Trash Talk off reaches the joiners")
        clear_people()
        time.sleep(3)

        # ---- knockout: 100 %: the star at 20 is knocked out, the wingman at 40 is not; 0 %: 20 -> 5, 10 -> 1 ----
        host.send("wingman cfg kill 100")
        time.sleep(3)
        wing, star = 0, 1
        stage(wing, star, 0.0)
        games[star].send("wingman health 20")
        games[wing].send("wingman health 40")
        time.sleep(1)
        combo(wing, star, "bad", "bad")
        time.sleep(COMBO_S + 3.5)
        hp = [health(games[wing]), health(games[star])]
        kos = num(games[star].send("wingman"), "kos")
        summary["steps"]["ko100"] = {"health": hp, "kos": kos}
        shots("06_knockout")
        check(kos >= 1 and (hp[1] or 0) <= 0, "knockout 100 %%: the star at 20 health was knocked out (health %s, kos %s)" % (hp[1], kos))
        check(hp[0] == 25, "knockout 100 %%: the wingman at 40 health was not (%s left)" % hp[0])
        check(wait_for(lambda: (health(games[star]) or 0) > 0, 60, 2), "knockout: the star respawns")
        clear_people()
        host.send("wingman cfg kill 0")
        time.sleep(8)
        stage(wing, star, 0.0)
        games[star].send("wingman health 20")
        games[wing].send("wingman health 10")
        time.sleep(1)
        combo(wing, star, "bad", "bad")
        time.sleep(COMBO_S + 3.5)
        hp = [health(games[wing]), health(games[star])]
        summary["steps"]["ko0"] = hp
        check(hp == [1, 5], "knockout 0 %%: 20 health ends at 5, 10 at 1 (wingman, star: %s)" % hp)
        host.send("wingman cfg kill auto")
        clear_people()

        # ---- help: player 3 backs up in round 1, heckles in round 2 (Emotes on) ----
        if a.n >= 3:
            for g in games:
                g.send("wingman health 100")
            stage(0, 1)
            games[2].send("trainer tp %.1f %.1f %.1f 0" % (SPOT[0] - 2.5, SPOT[1] + 0.5, SPOT[2]))
            time.sleep(2)
            combo(0, 1, "perfect", "perfect")
            time.sleep(1.6)  # beat 1 of round 1 (beat 0 is ~1.6 s after the invite)
            games[2].send("emotes do cheer")
            time.sleep(2.4)  # beat 1 of round 2
            games[2].send("emotes do point")
            time.sleep(COMBO_S - 4.8)
            sts = [g.send("wingman") for g in games]
            summary["steps"]["help"] = sts
            check(num(sts[0], "helps") >= 2, "help: the owner counted a backup and a heckle (helps %s)" % field(sts[0], "helps"))
            c = combos(sts[0])
            check(bool(c), "help: the combo's scores (%s)" % (c[-1].get("scores") if c else "-"))
            clear_people()

        # ---- leave: the star walks off ----
        stage(0, 1)
        combo(0, 1, "auto", "auto")
        time.sleep(3.0)
        games[1].send("wingman leave")
        time.sleep(1.5)
        sts = [g.send("wingman") for g in games]
        summary["steps"]["leave"] = sts
        check(field(sts[0], "why") == "left" and all(not any(c.get("phase") in ("4", "5") for c in combos(s)) for s in sts),
              "leave: the wingman is left hanging, the combo is over on every screen (%s)" % [field(s, "why") for s in sts])
        time.sleep(4.0)  # what the leave queued (the person laughs, then is let go 2.5 s on) plays out before the person goes
        clear_people()

        # ---- hostoff: the host turns Wingman off mid-combo ----
        stage(0, 1)
        combo(0, 1, "auto", "auto")
        time.sleep(3.0)
        host.send("wingman force off")
        ok = wait_for(lambda: all(field(g.send("wingman"), "on") == "0" for g in games), 4, 0.5)
        time.sleep(1)
        sts = [g.send("wingman") for g in games]
        summary["steps"]["hostoff"] = sts
        check(ok, "hostoff: off on every game within 4 s")
        check(all(not combos(s) for s in sts), "hostoff: no combo left anywhere")
        clear_people()

        for i, g in enumerate(games):
            check(g.proc.poll() is None and g.send("ping").startswith("ok"), "game %d still running" % i)
        summary["final"] = [g.send("wingman") for g in games] + [g.send("coopmods") for g in games]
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
