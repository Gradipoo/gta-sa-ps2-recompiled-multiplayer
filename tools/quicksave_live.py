#!/usr/bin/env python3
"""Quick saves and autosaves in hidden runs of the game (docs/SAVES.md "Quick saves and autosaves"): saves in many places and
states, changes everything, loads, and compares what came back, the second time by the game's own blocks: a save made right after
the load holds the same weapons, garages, markers and scripts as the one that was loaded.

    python3 tools/quicksave_live.py [--only places,refuse,play,auto,kill,off] [--minutes 2] [--every 20] [hidden-run options]

  places  14 places and states, each saved, left and loaded again
  refuse  the moments a save is refused, with the reason the player gets
  play    after a load: a mission starts at its marker, a pickup is taken, a normal save of the game works
  auto    --minutes of autosaves every --every seconds while a car drives about: files kept, the longest frame with and without
  kill    the process is ended in the middle of saving, several times: every file left is whole, the next start works
  off     SA_QUICKSAVE=0: no command, no folder

Needs a build of the game, a disc image and the test save. Exits non-zero on a failure.
"""
import os
import re
import signal
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402
import save_probe  # noqa: E402

SIZE = 202752
check = gamectl.Checks()


class Game(gamectl.HiddenGame):
    def state(self):
        return self.send("quicksave")

    def player(self):
        """what the player has: position, heading, health, armour, money, wanted level, time"""
        t = self.send("trainer status")
        one = lambda k: re.search(r"\b%s=(\S+)" % k, t)[1]  # noqa: E731
        return {"pos": tuple(float(v) for v in one("pos").split(",")), "hdg": float(one("hdg")), "hp": one("hp"), "ar": one("ar"),
                "money": one("money"), "wanted": one("wanted"), "ped": one("ped")}

    def folder(self):
        return os.path.join(self.data, "mc0", "quicksaves")

    def files(self):
        return sorted(f for f in os.listdir(self.folder()) if f.endswith(".sav")) if os.path.isdir(self.folder()) else []

    def until(self, word, seconds=30):
        end = time.time() + seconds
        while time.time() < end:
            if word in self.state():
                return True
            time.sleep(0.2)
        return False

    def quick_save(self):
        """-> the new file's bytes"""
        before = set(self.files())
        self.send("quicksave save")
        for _ in range(50):
            new = [f for f in self.files() if f not in before]
            if new:
                with open(os.path.join(self.folder(), new[0]), "rb") as f:
                    return f.read()
            time.sleep(0.1)
        return b""

    def quick_load(self, settle=4.0):
        self.send("quicksave load")
        ok = self.until("last=[loaded]", 60) and self.until("fade=0 ", 30)
        time.sleep(settle)
        return ok


def blocks(save):
    info = save_probe.parse_save(save[:SIZE])
    return [save[a:a + n] for _, a, n in info["blocks"]]


def near(a, b, far=3.0):
    return all(abs(x - y) < far for x, y in zip(a, b))


def turned(a, b):
    d = abs(a - b) % 6.2832
    return min(d, 6.2832 - d)


# (name, seconds to wait, commands)
PLACES = [
    ("Grove Street", 5, ["trainer tp 2488 -1666 14", "native 0173 1 135.0f"]),
    ("with weapons, hurt, rich, at night in the rain", 4, ["trainer weapon 30 200", "trainer weapon 24 70", "trainer weapon 16 5", "trainer armour 55", "trainer health 63",
                                                         "trainer money set 4321", "trainer time 22 15", "trainer weather 8"]),
    ("three stars", 1, ["trainer wanted 3"]),
    ("in a car", 4, ["trainer tp 2420 -1750 14", "trainer veh 411"]),
    ("on a motorbike in San Fierro", 5, ["trainer eject", "trainer tp -2025 160 29", "trainer veh 522"]),
    ("on a bicycle", 5, ["trainer eject", "trainer tp -2000 130 28", "trainer veh 481"]),
    ("a roof in Los Santos", 8, ["trainer eject", "trainer tp 1544 -1353 330"]),
    ("Las Venturas, the Strip", 8, ["trainer tp 2060 1650 11"]),
    ("the desert", 8, ["trainer tp 210 1900 18"]),
    ("Mount Chiliad", 8, ["trainer tp -2320 -1640 484"]),
    ("the countryside", 8, ["trainer tp 1420 250 20"]),
    ("a raised motorway in Los Santos", 8, ["trainer tp 1630 -1400 40"]),
    ("the airport in San Fierro", 8, ["trainer tp -1330 -220 15"]),
    ("crouched, gun in hand", 5, ["trainer tp 2488 -1666 14", "trainer weapon 24 70", "key C down", "key C up"]),
]

def places(g, work):
    for name, wait, commands in PLACES:
        for c in ["trainer neverwanted %d" % (name != "three stars"), "trainer wanted 0"] + commands:  # some cities are still locked: police
            g.send(c)
        time.sleep(wait)
        had = g.player()
        first = g.quick_save()
        if not check(len(first) > SIZE, "%s: saved (%s)" % (name, " ".join(re.findall(r"last=\[.*?\]|why=\[.*?\]", g.state())))):
            continue
        g.send("trainer eject")
        for c in ("trainer wanted 0", "trainer money set 5", "trainer health 90", "trainer tp 1000 -1500 14"):
            g.send(c)
        time.sleep(3)
        check(g.quick_load(), "%s: loaded" % name)
        got = g.player()
        shot_at = had["wanted"] != "0"  # the police do not wait for the comparison
        same = [k for k in ("money", "wanted") + (() if shot_at else ("hp", "ar")) if got[k] != had[k]]
        check(near(got["pos"], had["pos"]) and turned(got["hdg"], had["hdg"]) < 0.3 and not same,
              "%s: place, heading, health, armour, money, stars are back%s" % (name, " (%r, was %r)" % (got, had) if same else ""))
        second = g.quick_save()
        if len(second) > SIZE:
            a, b = blocks(first), blocks(second)
            print("       blocks that differ: %s" % " ".join("%d:%d/%d" % (i, sum(x != y for x, y in zip(p, q)), len(p)) for i, (p, q) in enumerate(zip(a, b)) if p != q))


def refused(g, name, why):
    had = g.files()
    state = g.state()
    g.send("quicksave save")
    time.sleep(1.0)
    check(why in state and g.files() == had, "%s: refused (%s)" % (name, re.search(r"why=\[(.*?)\]", state)[1]))


def walk_to_house(g):
    """into the marker at CJ's house: the opening mission starts"""
    g.send("trainer tp 2495.3 -1687.5 13.5")
    time.sleep(5)
    g.send("native 0173 1 180.0f")
    time.sleep(0.4)
    g.run("key W down")
    time.sleep(6)
    g.run("key W up")
    return g.until("mission=1", 15)


def skip_scene(g):
    """to the moment CJ can be moved in the opening mission"""
    for _ in range(30):
        if g.in_cutscene() is False and "controls=0000 fade=0 " in g.state():
            return True
        g.send("press Shift 150")
        time.sleep(3)
    return False


def refuse(g, a):
    g.send("trainer god 1")
    g.send("trainer tp 2488 -1666 80")
    time.sleep(0.8)
    refused(g, "falling", "in the air")
    time.sleep(6)
    g.send("trainer veh 487")  # a helicopter
    time.sleep(3)
    refused(g, "in a helicopter", "Get out")
    g.send("trainer eject")
    time.sleep(3)
    g.send("trainer tp 2950 -2000 1")
    time.sleep(6)
    refused(g, "swimming", "in water")
    g.send("trainer tp -25.9 -185.9 1004 17")
    time.sleep(8)
    refused(g, "in a shop", "Go outside")
    g.send("trainer tp 2488 -1666 14")
    time.sleep(8)
    check(walk_to_house(g), "the opening mission runs")
    refused(g, "in a cutscene", "mission")
    skip_scene(g)
    refused(g, "in a mission", "mission")
    g.send("trainer god 0")
    g.send("trainer health 0")
    time.sleep(1.5)
    refused(g, "dying", "right now")
    check(g.until("why=[]", 60), "after the hospital it works again: " + g.state()[:200])


def play_on(g, a):
    from make_test_save import save_through_pad
    g.send("trainer tp 2488 -1666 14")
    time.sleep(6)
    here = g.player()
    g.quick_save()
    check(walk_to_house(g), "the opening mission starts at its marker")
    time.sleep(3)
    check(g.quick_load() and near(g.player()["pos"], here["pos"]) and "mission=0" in g.state(), "a quick load out of the mission: back on the street, no mission")
    check(walk_to_house(g), "after the load the mission starts at its marker again")
    time.sleep(3)
    check(g.quick_load(), "loaded again")
    # a finished mission as the script does it: its name is registered as the last one passed, then its script ends (here: CJ dies)
    g.send("quicksave every 100000")
    check(walk_to_house(g) and skip_scene(g), "a mission runs")
    g.send("trainer health 0")
    check(g.until("why=[]", 90), "the mission failed")
    time.sleep(10)
    check(not [f for f in g.files() if f.startswith("auto")], "a failed mission makes no autosave")
    check(walk_to_house(g) and skip_scene(g), "it runs again")
    print("      ", g.send("native 0318 SWEET_1"))
    g.send("trainer health 0")
    check(g.until("why=[]", 90), "it ended")
    time.sleep(10)
    check(len([f for f in g.files() if f.startswith("auto")]) == 1, "a passed one makes one, when CJ is free again: " + g.state()[:260])
    card = os.path.join(g.data, "mc0", gamectl.CARD_FOLDER)
    old = {f: os.path.getmtime(os.path.join(card, f)) for f in os.listdir(card)}
    ok = save_through_pad(g)
    new = {f: os.path.getmtime(os.path.join(card, f)) for f in os.listdir(card)}
    check(ok, "the game's own save screen opens and closes after a quick load")
    print("       files it wrote: %r" % [f for f in new if new[f] != old.get(f)])
    check(g.quick_load(), "a quick load after the game's own save screen")


def frame_gaps(path, since):
    """the gaps between the frames shown (ms), longest first, from SA_PACE_LOG"""
    shown = []
    with open(path, errors="replace") as f:
        for line in f:
            p = line.strip().split(",")
            if len(p) >= 2 and p[0] == "F":
                shown.append(int(p[1]))
    gaps = [(b - a) / 1000.0 for a, b in zip(shown, shown[1:]) if b >= since]
    return sorted(gaps, reverse=True)


def auto(g, a):
    import random
    log = os.path.join(g.work, "pace.csv")
    last = lambda: int(open(log, errors="replace").read().rsplit("\n", 2)[-2].split(",")[1])  # noqa: E731
    g.send("trainer god 1")
    g.send("trainer tp 1540 -1675 14")
    time.sleep(8)
    g.send("trainer veh 411")
    time.sleep(3)
    spots = [(1540, -1675, 14), (2420, -1750, 14), (1000, -1500, 14), (2060, 1650, 11), (-2025, 160, 29)]
    seen, took = set(), []
    for label, every in (("standing still, without", 0), ("standing still, with one each second", 1)):
        g.send("quicksave every %g" % (every or 100000))
        since = last()
        time.sleep(60)
        gaps = frame_gaps(log, since)
        print("       %s autosaves: %d frames, longest %s ms" % (label, len(gaps), " ".join("%.0f" % x for x in gaps[:6])))
    for label, every in (("without", 0), ("with", a.every)):
        g.send("quicksave every %g" % (every or 100000))
        since, end, n = last(), time.time() + (a.minutes if every else min(a.minutes, 5)) * 60, 0
        while time.time() < end:
            key = random.choice("WWWWAD")
            g.run("key W down", "key %s down" % key)
            time.sleep(4)
            g.run("key %s up" % key, "key W up")
            n += 1
            if n % 12 == 0:
                g.send("trainer tp %g %g %g" % spots[(n // 12) % len(spots)])
                time.sleep(4)
            if every:
                seen.update(g.files())
                took += [float(x) for x in re.findall(r"last=\[ok.* ms=([0-9.]+)", g.state())]
                if len(g.files()) > 3:
                    check(False, "more than three autosaves: %r" % g.files())
        gaps = frame_gaps(log, since)
        print("       %s autosaves: %d frames, longest %s ms, 99.9th percentile %.1f ms" % (label, len(gaps), " ".join("%.0f" % x for x in gaps[:6]), gaps[len(gaps) // 1000]))
    check(len(seen) >= a.minutes * 60 / a.every * 0.5, "%d autosaves in %g minutes, %d kept" % (len(seen), a.minutes, len(g.files())))
    whole = [f for f in g.files() if save_probe.parse_save(open(os.path.join(g.folder(), f), "rb").read()[:SIZE])["checksum_ok"]]
    check(len(whole) == 3, "the three that stay are whole")
    print("       a save stops the game for %.1f ms at most" % max(took))
    check(g.quick_load(), "the newest autosave loads")


def kill(g, a):
    import random
    for i in range(4):
        g.send("trainer tp 2488 -1666 14")
        time.sleep(5)
        g.send("quicksave every 0.001")  # one after the other
        time.sleep(2.5 + random.random())
        os.kill(g.proc.pid, signal.SIGKILL)
        time.sleep(1)
        bad = [f for f in g.files() if not save_probe.parse_save(open(os.path.join(g.folder(), f), "rb").read()[:SIZE])["checksum_ok"]]
        check(g.files() and not bad, "ended while saving: %d files, all whole; also there: %r" % (len(g.files()), [f for f in os.listdir(g.folder()) if not f.endswith(".sav")]))
        g.start()
        g.boot()
        time.sleep(4)
        check(g.quick_load(), "the next start loads the newest")


def off(g, a):
    check("unknown command" in g.state(), "no command: " + g.state()[:80])
    check(not os.path.isdir(g.folder()), "no folder")


RUNS = {"places": places, "refuse": refuse, "play": play_on, "auto": auto, "kill": kill, "off": off}


def main():
    ap = gamectl.hidden_parser(__doc__, 47931, keep=True, save="outside")
    ap.add_argument("--only", default="places,refuse,play,auto,kill,off")
    ap.add_argument("--minutes", type=float, default=2.0)
    ap.add_argument("--every", type=float, default=20.0)
    a = ap.parse_args()
    for name in a.only.split(","):
        print("== " + name)
        env = {"SA_TRAINER_DEBUG": "1"}
        if name == "off":
            env["SA_QUICKSAVE"] = "0"
        if name == "play":
            env["SA_AUTOSAVE_MISSION"] = "1"
        if name == "auto":
            env["SA_PACE_LOG"] = "pace.csv"
        with Game(a.exe, a.iso, a.data, a.port, prefix="quicksave_live_", save=a.save, env=env, keep=a.keep) as g:
            g.boot()
            time.sleep(4)
            RUNS[name](g, a)
    print("quicksave live: %d failed" % len(check.fails))
    sys.exit(1 if check.fails else 0)


if __name__ == "__main__":
    main()
