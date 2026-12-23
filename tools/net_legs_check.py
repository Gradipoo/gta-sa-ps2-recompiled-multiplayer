#!/usr/bin/env python3
"""How a player who moves with a gun looks in the other player's game (docs/MULTIPLAYER.md), with two real hidden games. The guest aims and fires a
pistol, a small SMG, an MP5 and a rifle while walking forward, back, to each side, across and in a curve; the host watches from the side.

    python3 tools/net_legs_check.py --exe build/sa --iso GAME.iso --data EMPTY_FOLDER [--shots FOLDER] [--weapons 22 29]

Then an MP5 and an AK-47 in the hands of somebody who is good with them (only then the game lets them walk and fire), a pistol locked onto a person,
and crouching. SA_NET_LEGS=0: the legs as they were without sa_net_legs.cpp; this check must fail then.

Both games write down every frame which animations run on that person (`net trace`): the legs must do the same in both, at about the same speed.
Exits non-zero when a check fails.
"""
import math
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402
from net_feel_check import SPOT  # noqa: E402
from net_harm_check import lua, target_mod  # noqa: E402
from net_play_check import together, waitFor  # noqa: E402

LEGS = {0: "walk", 1: "run", 2: "sprint", 3: "idle", 49: "gun stand", 50: "gun forward", 51: "gun left", 52: "gun back", 53: "gun right"}
WEAPONS = {22: "pistol", 28: "micro SMG", 29: "MP5", 30: "AK-47"}
WAYS = [("forward", "W"), ("back", "S"), ("left", "A"), ("right", "D"), ("across", "WD")]


def frames_of(path):
    """every frame: {'anims': {id: (weight, speed)}, 'p1': place, 's1': the owner's place, 'is1': what it does, 'shots': bullets}"""
    out = []
    with open(path) as f:
        for line in f:
            r = {"t": float(re.search(r" t=([\d.]+)", line).group(1)), "anims": {}}
            m = re.search(r" anims1=(\S*)", line)
            if m:
                for one in m.group(1).split("+"):
                    if one.count(":") == 2:
                        a, w, v = one.split(":")
                        r["anims"][int(a)] = (float(w), float(v))
            for key in ("p1", "s1", "is1", "shot1"):
                m = re.search(r" %s=(\S+)" % key, line)
                r[key] = [float(v) for v in re.findall(r"-?\d+(?:\.\d+)?", m.group(1))] if m else None
            out.append(r)
    return out


def steps(some):
    """share of the weight of each way of moving the legs, and the speed of the strongest"""
    sums, speeds = {}, {}
    for r in some:
        for a, (w, v) in r["anims"].items():
            if a in LEGS:
                sums[a] = sums.get(a, 0) + w
                speeds.setdefault(a, []).append(v)
    total = sum(sums.values()) or 1
    share = {a: s / total for a, s in sums.items() if s / total > 0.05}
    best = max(share, key=share.get) if share else None
    return share, best, sorted(speeds[best])[len(speeds[best]) // 2] if best is not None else 0


def told(share, speed):
    return " ".join("%s %.0f%%" % (LEGS[a], 100 * s) for a, s in sorted(share.items(), key=lambda x: -x[1])) + " x%.2f" % speed


def main():
    ap = gamectl.hidden_parser(__doc__, 48470, keep=True, save="outside")
    ap.add_argument("--shots", help="a folder for pictures")
    ap.add_argument("--weapons", type=int, nargs="+", default=sorted(WEAPONS))
    ap.add_argument("--parts", nargs="+", choices=("guns", "good", "lock", "crouch"), default=("guns", "good", "lock", "crouch"))
    a = ap.parse_args()
    shots = a.shots and os.path.abspath(a.shots)
    if shots:
        os.makedirs(shots, exist_ok=True)
    check = gamectl.Checks()
    mod = target_mod(os.path.join(a.data, "..", "legs_mod"))
    games = [gamectl.HiddenGame(a.exe, a.iso, a.data, a.port + i, mods=[mod], keep=a.keep, prefix="legs_%d_" % i, save=a.save) for i in range(2)]
    host, guest = games

    def stand(g, dx, dy, heading):
        lua(g, "player.teleport(%f, %f, %f) player.setHeading(%f) game.native('SET_CAMERA_BEHIND_PLAYER')" % (SPOT[0] + dx, SPOT[1] + dy, SPOT[2], heading))

    def phase(name, keys, mouse, turn=0.0, picture=False, seconds=2.2, crouch=False):
        """(the guest's own frames, the host's frames of it) while it moves like that"""
        stand(guest, 0, 0, 0)
        time.sleep(0.7)
        if crouch:
            waitFor(lambda: (guest.send("press C 100"), time.sleep(1.0), re.search(r" is1=(\d+)", guest.send("net")))[2].group(1) == "1", 8, 0.1)
        files = [os.path.join(g.work, "legs_%s.trace" % re.sub(r"\W+", "_", name)) for g in games]
        guest.run(*["key %s down" % k for k in mouse])
        time.sleep(0.6)
        guest.run(*["key %s down" % k for k in keys])
        time.sleep(0.6)
        for g, f in zip(games, files):
            g.send("net trace " + f)
        end, n = time.time() + seconds, 0
        while time.time() < end:
            if turn:
                guest.send("mouse %d 0 1" % turn)
            if picture and shots and n < 4:
                host.send("screenshot " + os.path.join(shots, "%s_%d.png" % (re.sub(r"\W+", "_", name), n)))
                n += 1
            time.sleep(0.08)
        for g in games:
            g.send("net trace")
        guest.run(*["key %s up" % k for k in list(keys) + list(mouse)])
        time.sleep(0.4)
        return frames_of(files[1]), frames_of(files[0])

    def judge(name, own, seen, gun=True):
        (a_share, a_best, a_speed), (b_share, b_best, b_speed) = steps(own), steps(seen)
        speed = sorted(math.hypot(0, r["is1"][3]) for r in own)[len(own) // 2]
        away = sorted(math.dist(r["p1"][:3], r["s1"][3:6]) for r in seen if r["p1"] and r["s1"])
        bullets = [rs[-1]["shot1"][0] - rs[0]["shot1"][0] if rs[0]["shot1"] and rs[-1]["shot1"] else 0 for rs in (own, seen)]
        held = sum(int(r["is1"][0]) & 8 > 0 for r in seen) / max(1, len(seen))
        print("     %-28s %.1f m/s, bullets %d / %d, gun up %.0f%%, off %.2f m\n        own:  %s\n        seen: %s" %
              (name, speed, bullets[0], bullets[1], 100 * held, away[len(away) // 2], told(a_share, a_speed), told(b_share, b_speed)), flush=True)
        alike = sum(min(a_share.get(k, 0), b_share.get(k, 0)) for k in LEGS)
        check(alike > 0.6, "%s: the legs do the same in both games (%.0f%%)" % (name, 100 * alike))
        if a_best == b_best and a_speed > 0.2:
            check(0.6 < b_speed / a_speed < 1.5, "%s: as fast (%.2f, %.2f)" % (name, a_speed, b_speed))
        if gun:
            check(held > 0.9, "%s: it holds the gun up" % name)
        check(abs(bullets[0] - bullets[1]) <= 2, "%s: the same bullets" % name)

    try:
        together(*[g.boot for g in games])
        for g in games:
            g.run("trainer god 1", "trainer neverwanted 1", "trainer weather 1", "trainer time 12 0 freeze", "density 0 0")
        stand(guest, 0, 0, 0)
        host.send("net host 127.0.0.1:7847")
        guest.send("net join 127.0.0.1:7847")
        stand(host, 5.5, 2.0, 90)
        if not check(waitFor(lambda: " p1=foot" in host.send("net"), 40), "the host sees the guest"):
            return 1
        time.sleep(6)
        both = ["MouseRight", "MouseLeft"]
        for w in a.weapons if "guns" in a.parts else ():
            what = WEAPONS.get(w, str(w))
            guest.send("trainer weapon %d 9000" % w)
            time.sleep(1.5)
            for way, keys in WAYS:
                judge("%s, fires, %s" % (what, way), *phase("%s fires %s" % (what, way), keys, both, picture=way in ("forward", "right")))
            judge("%s, aims, forward" % what, *phase("%s aims forward" % what, "W", both[:1]))
            judge("%s, fires, in a curve" % what, *phase("%s fires curve" % what, "W", both, turn=12))
            judge("%s, fires, stands" % what, *phase("%s fires stands" % what, "", both))
            judge("%s, away from the gun" % what, *phase("%s walks" % what, "W", []), gun=False)
        for skill in (76, 77):  # SMG, AK-47
            lua(guest, "game.native(0x062A, %d, 1000.0)" % skill)
        for w in (29, 30) if "good" in a.parts else ():
            guest.send("trainer weapon %d 9000" % w)
            time.sleep(1.5)
            for way, keys in WAYS:
                judge("good with the %s, %s" % (WEAPONS[w], way), *phase("good %s %s" % (WEAPONS[w], way), keys, both, picture=way in ("left", "right")))
        guest.run("freeaim 0", "trainer weapon 22 9000")
        lua(guest, "T = world.spawnPed(7, 4, %f, %f, %f) ped.setHealth(T, 1000) game.native(0x04D7, T, 1)" % (SPOT[0], SPOT[1] + 9, SPOT[2] - 1))
        time.sleep(1.5)
        for way, keys in WAYS if "lock" in a.parts else ():
            judge("pistol locked on, %s" % way, *phase("pistol locked %s" % way, keys, both[:1], picture=way == "right"))
        guest.send("freeaim 1")
        lua(guest, "world.deletePed(T)")
        for name, keys, mouse in (("crouched, walks", "W", []), ("crouched, fires", "", both)) if "crouch" in a.parts else ():
            own, seen = phase(name, keys, mouse, picture=True, crouch=True)
            low = [sum(int(r["is1"][0]) & 1 for r in rs) / len(rs) for rs in (own, seen)]
            print("     %s: own %s\n                      seen %s, crouched %.0f%% / %.0f%%" % (name, own[-1]["anims"], seen[-1]["anims"], 100 * low[0], 100 * low[1]))
            check(min(low) > 0.9 and set(own[-1]["anims"]) <= set(seen[-1]["anims"]), "%s: the same in both games" % name)
        for g in games:
            check(g.send("trainer status").startswith("ok ped="), "the game still runs")
    finally:
        for g in games:
            g.close()
    print("%d failed" % len(check.fails))
    return 1 if check.fails else 0


if __name__ == "__main__":
    sys.exit(main())
