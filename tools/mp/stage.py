#!/usr/bin/env python3
"""One set of hidden games that stays open between tests: start it once, then start missions, fast-forward the waiting and look.

    python3 tools/mp/stage.py up -n 3            host + joiners, loaded from the test save, connected (Story together on)
    python3 tools/mp/stage.py mission 17         the host starts mission 17 (Drive-By) at its marker; fails unless every friend has it
    python3 tools/mp/stage.py skip               the host skips the scenes that run now
    python3 tools/mp/stage.py wait 60            60 seconds of game time, as fast as the computer can; then real time again
    python3 tools/mp/stage.py check              every game runs, is connected, and shows everybody where they are
    python3 tools/mp/stage.py abort              ends the mission and puts the host's story, money and place back: `mission 17` again
    python3 tools/mp/stage.py times              where the minutes went, per kind of step
    python3 tools/mp/stage.py down               ends the games

`trainer quest list` names the missions and their numbers. Other checks use the open games too: `for g in stage.attach(): g.send(...)`.

FAST-FORWARD IS FOR WAITING ONLY. The games then run on a fixed step without a frame limit, but the network runs on the real clock: a
friend who runs at three times the speed arrives in fewer, larger steps. Movement, shots, sync and scenes are judged in real time.
`mission` starts it as the trainer does (its place, then the game's own command 0417). A fault seen only that way is checked once from
the real marker before it counts. Exit code: 0 good, 1 a check failed, 2 the tool or its setup."""
import argparse
import json
import math
import os
import sys
import time
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import paths  # noqa: E402
import netview  # noqa: E402  (tools/netview.py)
from gamectl import HiddenGame, port_taken, reply_fields, until  # noqa: E402

PORT, NET = 48900, 7860
STEP = 33  # ms of game time in a frame: the PS2's own 30 a second, which the scripts and the physics were made for
FAR = 8.0  # m between a player and its copy, standing or walking


class Failed(Exception):
    """a check that failed (exit 1); everything else that goes wrong is the tool's or the setup's (exit 2)"""


class Attached(HiddenGame):
    """a game that an earlier call has started"""

    def __init__(self, row):
        self.port, self.pid, self.work, self.log_path = row["port"], row["pid"], row["work"], row["log"]
        self.timeout, self.save, self.proc, self.keep = 60.0, None, None, True

    def end(self, limit=20.0):
        """quits it; True when it is gone. A game that does not listen is not killed: its number may belong to another program by now."""
        try:
            self.send("quit", 5)
        except OSError:
            pass
        until = time.time() + limit
        while time.time() < until:
            if not port_taken(self.port):
                return True
            time.sleep(0.3)
        os.kill(self.pid, 9)  # it still has our port, so the number is still its own
        return True


def folder():
    return os.path.join(paths.runs(), "stage")


def load():
    try:
        with open(os.path.join(folder(), "stage.json"), encoding="utf-8") as f:
            return json.load(f)
    except OSError:
        raise SystemExit("error: no games are open: python3 tools/mp/stage.py up") from None


def attach(state=None):
    """the open games, the host first"""
    return [Attached(row) for row in (state or load())["games"]]


def note(what, seconds, **more):
    os.makedirs(folder(), exist_ok=True)
    with open(os.path.join(folder(), "times.jsonl"), "a", encoding="utf-8") as f:
        f.write(json.dumps(dict(what=what, s=round(seconds, 1), at=time.strftime("%Y-%m-%d %H:%M:%S"), **more)) + "\n")


def each(games, what):
    """what(game) in all games at once; the first exception goes on"""
    with ThreadPoolExecutor(len(games)) as pool:
        return list(pool.map(what, games))


def ask(g, command, timeout=60.0):
    r = g.send(command, timeout)
    if not r.startswith("ok"):
        raise RuntimeError("port %d: %s -> %s" % (g.port, command, r or "(no answer)"))
    return r


def set_step(games, ms):
    each(games, lambda g: ask(g, "timing step %d" % ms))


class fast:
    """with fast(games): ...   without a frame limit inside; real time again afterwards, whatever happened"""

    def __init__(self, games, ms=STEP):
        self.games, self.ms = games, ms

    def __enter__(self):
        try:
            set_step(self.games, self.ms)
        except BaseException:
            self.__exit__()
            raise

    def __exit__(self, *exc):
        failed = []
        for g in self.games:  # one that is gone must not leave the others fast
            try:
                ask(g, "timing step 0", 10)
            except (OSError, RuntimeError) as e:
                failed.append(str(e))
        if failed and not (exc and exc[0]):
            raise RuntimeError("not back in real time: " + "; ".join(failed))
        return False


def frames(g):
    return int(ask(g, "trainer ticks").split()[1])


def pass_time(games, seconds, ms=STEP):
    """`seconds` of game time in every game; how many times faster than real time the slowest one was"""
    want, begin = int(seconds * 1000 / ms), time.time()
    with fast(games, ms):
        first = each(games, frames)
        limit, last, moved = time.time() + 30 + seconds * 2, first, time.time()
        while True:
            now = each(games, frames)
            if all(n - f >= want for n, f in zip(now, first)):
                break
            if now != last:
                last, moved = now, time.time()
            if time.time() - moved > 30 or time.time() > limit:
                raise Failed("the games did not get through %.0f s of game time: frames %s of %d" % (seconds, [n - f for n, f in zip(now, first)], want))
            time.sleep(0.05)
    return seconds / max(0.001, time.time() - begin)


def story(g):
    return reply_fields(ask(g, "coopstory"))


def up(a):
    if os.path.exists(os.path.join(folder(), "stage.json")):
        if any(port_taken(g.port) for g in attach()):
            raise SystemExit("error: games are open already: use them, or `stage.py down` first")
        os.remove(os.path.join(folder(), "stage.json"))
    paths.no_portmap()
    exe, iso, begin = paths.exe(paths.repo()), paths.iso(), time.time()
    run = os.path.join(folder(), time.strftime("%Y%m%d-%H%M%S"))
    games = []
    try:
        for i in range(a.n):
            data = os.path.join(run, "data%d" % i)
            for sub in ("cache", "mc0", "mc1"):
                os.makedirs(os.path.join(data, sub))
            games.append(HiddenGame(exe, iso, data, paths.port(PORT) + i, keep=True, work=os.path.join(run, "c%d" % i), save=a.save, timeout=60.0,
                                    env={"SA_NET_STORY": "0" if a.no_story else "1"}, kept_note=None))
        with open(os.path.join(folder(), "stage.json"), "w", encoding="utf-8") as f:  # from now on `down` finds them, also when this call is cut off
            json.dump({"games": [{"port": g.port, "pid": g.proc.pid, "work": g.work, "log": g.log_path} for g in games], "exe": exe, "run": run}, f, indent=1)

        def boot(g):
            if not g.wait(300):
                raise RuntimeError("the game on port %d did not answer" % g.port)
            if a.save == "none":
                ready = g.skip_cutscenes() and g.settle_intro()
            else:
                ready = g.load_save() and g.save_state() != "refused"
            if not ready:
                raise RuntimeError("the game on port %d did not get to the street; its log: %s" % (g.port, g.log_path))
            ask(g, "timing cap %d" % a.fps)  # settings without a frame rate run at 30
        each(games, boot)
        booted = time.time()
        ask(games[0], "net host %d %s" % (paths.port(NET), netview.CODE))
        for g in games[1:]:
            ask(g, "net join 127.0.0.1:%d %s" % (paths.port(NET), netview.CODE))
        def missing():
            return netview.not_together([g.send("net") for g in games])
        if not until(lambda: not missing(), 60):
            raise RuntimeError("not everybody is in: " + "; ".join(missing()))
    except BaseException:
        for g in games:
            g.stop()
        if os.path.exists(os.path.join(folder(), "stage.json")):
            os.remove(os.path.join(folder(), "stage.json"))
        raise
    note("start", booted - begin, n=a.n)
    note("connect", time.time() - booted, n=a.n)
    print("%d games open and connected after %.0f s (start %.0f, connect %.0f). Run folder: %s" % (a.n, time.time() - begin, booted - begin, time.time() - booted, run))
    if a.stay:  # for a shell that ends its programs with itself: run this in the background, `down` ends it
        until(lambda: not os.path.exists(os.path.join(folder(), "stage.json")), 1e9)


def quest_state(host):
    return reply_fields(ask(host, "trainer quest status"))


def abort(games):
    """back to before the mission; nothing to do when none runs"""
    host = games[0]
    now = quest_state(host)
    if now.get("state") == "idle":
        if now.get("onmission") != "0":
            raise RuntimeError("a mission runs that the trainer did not start: end it in the game (or `down` and `up`)")
        return
    if now.get("state") != "restoring":
        host.send("trainer quest abort")
    if not until(lambda: (lambda s: s.get("state") == "idle" and s.get("onmission") == "0")(quest_state(host)), 90):
        raise Failed("the mission did not end: %s" % quest_state(host))
    if not until(lambda: all(story(g).get("hostMission") == "-1" for g in games[1:]), 20):
        raise Failed("the friends still have the host's mission: %s" % [story(g).get("hostMission") for g in games[1:]])


def skip(games, calm=5.0, limit=120.0):
    """the host presses Cross while a scene plays, until none has played for `calm` seconds. How many scenes there were"""
    host, quiet, seen, end = games[0], time.time(), set(), time.time() + limit
    begin, first, presses = quiet, None, 0
    while time.time() - quiet < calm:
        s = story(host)
        if s.get("inCut") == "1":
            quiet = time.time()
            first = first or quiet
            seen.add(s.get("cutSeq"))
            host.send("press Shift 150")
            presses += 1
            if quiet > end:
                raise Failed("the scene %s does not end" % s.get("cut"))
        time.sleep(0.5)
    if first:
        note("- to scene", first - begin)
        note("- in scene", quiet - first, presses=presses)
    note("- calm", time.time() - quiet)
    return len(seen)


def mission(games, number, scenes=False):
    host = games[0]
    abort(games)
    begin = time.time()
    r = host.send("trainer quest start %d" % number, 120)
    if not r.startswith("ok"):
        raise RuntimeError("mission %d did not start: %s" % (number, r))
    want, started = str(number), time.time()

    def heard():
        return [story(host).get("mission")] + [story(g).get("hostMission") for g in games[1:]]
    if not until(lambda: all(m == want for m in heard()), 20):
        raise Failed("mission %d runs, but not for everybody: %s (the host's, then what each friend has of it)" % (number, heard()))
    note("- start", started - begin, mission=number)  # "-": a part of the mission line
    note("- shared", time.time() - started, mission=number)
    return 0 if scenes else skip(games)


def check(games):
    """[] or what is wrong right now"""
    before = each(games, frames)
    time.sleep(1.0)
    bad = ["game %d stands still" % i for i, (a, b) in enumerate(zip(before, each(games, frames))) if a == b]
    replies = each(games, lambda g: g.send("net"))
    bad += netview.not_together(replies)
    for i, r in enumerate(replies):
        for n, p in netview.players(r).items():
            if p["body"] != "away" and math.dist(p["at"], p["says"]) > FAR:
                bad.append("game %d shows player %d %.0f m from where that player is" % (i, n, math.dist(p["at"], p["says"])))
    for i, g in enumerate(games):
        crashes = os.path.join(g.work, "crashes")
        if os.path.isdir(crashes) and os.listdir(crashes):
            bad.append("game %d wrote a crash report: %s" % (i, crashes))
    return bad


def times():
    rows = {}
    try:
        with open(os.path.join(folder(), "times.jsonl"), encoding="utf-8") as f:
            for line in f:
                e = json.loads(line)
                n, s = rows.get(e["what"], (0, 0.0))
                rows[e["what"]] = (n + 1, s + e["s"])
    except OSError:
        pass
    for what, (n, s) in sorted(rows.items(), key=lambda kv: -kv[1][1]):
        print("%-10s %4d x  %7.1f min  %6.1f s each" % (what, n, s / 60, s / n))


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="do", required=True)
    p = sub.add_parser("up")
    p.add_argument("-n", type=int, default=3, choices=range(2, 9), help="games, the host included")
    p.add_argument("--save", default="outside", help="the test save to start from (tools/make_test_save.py); none: a new game, which has its opening mission in the way")
    p.add_argument("--fps", type=int, default=60)
    p.add_argument("--no-story", action="store_true", help="Story together off")
    p.add_argument("--stay", action="store_true", help="do not return before `down`")
    p = sub.add_parser("mission")
    p.add_argument("number", type=int)
    p.add_argument("--scenes", action="store_true", help="leave the scenes alone")
    p = sub.add_parser("wait")
    p.add_argument("seconds", type=float, help="of game time")
    for name in ("skip", "abort", "check", "times", "down"):
        sub.add_parser(name)
    a = ap.parse_args(argv)
    try:
        if a.do == "up":
            up(a)
            return 0
        if a.do == "times":
            times()
            return 0
        games, begin = attach(), time.time()
        if a.do == "mission":
            scenes = mission(games, a.number, a.scenes)
            print("mission %d runs for all %d players after %.0f s, %d scenes skipped" % (a.number, len(games), time.time() - begin, scenes))
        elif a.do == "skip":
            print("%d scenes skipped" % skip(games))
        elif a.do == "wait":
            print("%.0f s of game time, %.1f times as fast as real time" % (a.seconds, pass_time(games, a.seconds)))
        elif a.do == "abort":
            abort(games)
            print("no mission runs, the host is back where it was")
        elif a.do == "check":
            bad = check(games)
            print("\n".join("FAIL " + b for b in bad) or "ok: %d games run and show each other" % len(games))
            note("check", time.time() - begin)
            return 1 if bad else 0
        elif a.do == "down":
            each(games, lambda g: g.end())
            os.remove(os.path.join(folder(), "stage.json"))
            print("%d games ended" % len(games))
        note(a.do, time.time() - begin)
        return 0
    except Failed as e:
        print("FAIL " + str(e))
        return 1
    except (OSError, RuntimeError) as e:
        print("error: %s" % e)
        return 2


if __name__ == "__main__":
    sys.exit(main())
