#!/usr/bin/env python3
"""Multiplayer with real games (docs/MULTIPLAYER.md): starts two to eight hidden games on this computer, connects them over
127.0.0.1, moves the players and compares where each really is with where the other games show it.

    python3 tools/net_live_check.py --exe build/sa --iso GAME.iso --data EMPTY_FOLDER
    ... --players 3                  a third game joins
    ... --link 50 20 5               every game's datagrams leave 50..70 ms late and 5 % are lost
    ... --shots FOLDER               a picture of every game at the same moment, on foot and in cars

Two numbers for every pair. "path": how far the copy is from the way the player really took (where it was when it was sent): bad
interpolation or a wrong position. "now": how far it is from where the player is at that moment; that grows with the speed and the
delay (about 40 ms of interpolation and the way between the computers), so it is only measured. Both games use this computer's
clock. Exits non-zero when a check fails.
"""
import bisect
import math
import os
import re
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402

SPOT = (1520.0, -2593.0, 13.6)  # the airport's runway: flat, open, no traffic
EAST = -90.0  # along it
MAX_GAP_MS = 100.0  # the real way is only known where the player's own game answered at least this often


def parse_net(reply):
    """The `net` reply as {'t': ms, 'me': (body, x, y, z, heading, speed) or None, 'others': {n: (body, x, y, z, gait, weapon, health)}}."""
    t = re.search(r" t=([\d.]+)", reply)
    if not t:
        return None

    def values(text):
        words = text.split(",")
        return (words[0],) + tuple(float(w) for w in words[1:])
    me = re.search(r" me=(\S+)", reply)
    others = {int(n): values(v) for n, v in re.findall(r" p(\d)=(\S+)", reply)}
    return {"t": float(t.group(1)), "me": values(me.group(1)) if me else None, "others": others}


class Recorder:
    """Asks every game for its `net` line all the time, one thread each."""

    def __init__(self, games):
        self.rows = [[] for _ in games]
        self.stop = False
        self.threads = [threading.Thread(target=self.follow, args=(i, g), daemon=True) for i, g in enumerate(games)]
        for t in self.threads:
            t.start()

    def follow(self, i, g):
        while not self.stop:
            try:
                row = parse_net(g.send("net"))
            except OSError:
                row = None
            if row:
                self.rows[i].append(row)
            time.sleep(0.01)

    def end(self):
        self.stop = True
        for t in self.threads:
            t.join()
        return self.rows


def place_at(track, t):
    """Where a player was at `t`, between two samples of its own game; None outside them."""
    k = bisect.bisect_left([r["t"] for r in track], t)
    if k == 0 or k >= len(track):
        return None
    a, b = track[k - 1], track[k]
    f = (t - a["t"]) / max(1e-6, b["t"] - a["t"])
    return [a["me"][1 + i] + (b["me"][1 + i] - a["me"][1 + i]) * f for i in range(3)]


def pair_errors(rows, who, seen_by, body):
    """(samples, mean path error, worst path error, mean distance now, mean speed) of player `who` in game `seen_by`."""
    track = [r for r in rows[who] if r["me"] and r["me"][0] == body]
    times = [r["t"] for r in track]
    path, now = [], []
    for r in rows[seen_by]:
        g = r["others"].get(who)
        here = place_at(track, r["t"])
        if not g or g[0] != body or not here:
            continue
        lo, hi = bisect.bisect_left(times, r["t"] - 500.0), bisect.bisect_right(times, r["t"])
        near = track[lo:hi]
        if len(near) < 2 or max(b["t"] - a["t"] for a, b in zip(near, near[1:])) > MAX_GAP_MS:
            continue  # a busy computer: nobody looked where the player went in between
        # the nearest point of the way it took in the last half second
        best = 1e9
        for a, b in zip(near, near[1:]):
            p, q = a["me"][1:4], b["me"][1:4]
            d = [q[i] - p[i] for i in range(3)]
            length = sum(v * v for v in d)
            f = max(0.0, min(1.0, sum((g[1 + i] - p[i]) * d[i] for i in range(3)) / length)) if length > 1e-9 else 0.0
            best = min(best, math.dist(g[1:4], [p[i] + d[i] * f for i in range(3)]))
        path.append(best)
        now.append(math.dist(g[1:4], here))
    speeds = [r["me"][5] for r in track]
    if not path:
        return 0, 0.0, 0.0, 0.0, 0.0
    return len(path), sum(path) / len(path), max(path), sum(now) / len(now), sum(speeds) / len(speeds)


def main():
    ap = gamectl.hidden_parser(__doc__, 47720, keep=True, save="outside")
    ap.add_argument("--players", type=int, default=2, choices=range(2, 9), metavar="2..8")
    ap.add_argument("--net-port", type=int, default=47790, help="the UDP port of the hosting game, on 127.0.0.1 only")
    ap.add_argument("--link", type=int, nargs=3, metavar=("DELAY", "JITTER", "LOSS"), help="ms, ms, percent")
    ap.add_argument("--shots", help="a folder for pictures")
    a = ap.parse_args()
    check = gamectl.Checks()
    at = "127.0.0.1:%d" % a.net_port
    games = []
    try:
        for i in range(a.players):
            games.append(gamectl.HiddenGame(a.exe, a.iso, a.data, a.port + i, env={"SA_NET_HOST" if i == 0 else "SA_NET_JOIN": at, "SA_NET_PLAYERS": str(a.players)},
                                            keep=a.keep, prefix="net_live_%d_" % i, save=a.save))
        boots = [threading.Thread(target=g.boot) for g in games]  # each game's load menu wants its key presses soon
        for b in boots:
            b.start()
        for b in boots:
            b.join()
        end = time.time() + 30
        want = "players=%d " % ((1 << a.players) - 1)
        while time.time() < end and not all(want in g.send("net") for g in games):
            time.sleep(0.5)
        if not check(all(want in g.send("net") for g in games), "%d games are in one session" % a.players):
            print("\n".join(g.send("net") for g in games))
            return 1
        order = [int(re.search(r" id=(\d)", g.send("net")).group(1)) for g in games]
        games = [g for _, g in sorted(zip(order, games), key=lambda x: x[0])]  # games[n] is player n now
        if a.link:
            for g in games:
                g.send("net link %d %d %d" % tuple(a.link))
        def go(g, i, gap):  # the host in front, the guests behind it, each a little to the side
            g.send("trainer tp %.1f %.1f %.1f" % (SPOT[0] - gap * i, SPOT[1] + (0.0, 1.5, -1.5, 3.0, -3.0, 0.75, -0.75, 2.25)[i] * gap / 4.0, SPOT[2]))

        def turn(g, heading):
            g.run("native 0173 1 %.1ff" % heading, "native 0373")  # SET_CHAR_HEADING of this player, SET_CAMERA_BEHIND_PLAYER

        for i, g in enumerate(games):
            g.run("trainer weather 1", "trainer time 12 0 freeze", "trainer god on", "density 0 0")
            go(g, i, 4.0)
        time.sleep(10)
        for i, g in enumerate(games):
            turn(g, EAST if i else EAST + 180.0)  # the guests look at the host, the host at them
        time.sleep(2)

        def pictures(name):
            if a.shots:
                os.makedirs(a.shots, exist_ok=True)
                shots = [threading.Thread(target=g.send, args=("screenshot %s" % os.path.join(os.path.abspath(a.shots), "%s_player%d.png" % (name, i)),))
                         for i, g in enumerate(games)]
                for s in shots:
                    s.start()
                for s in shots:
                    s.join()

        def judge(rows, body, limit):
            for who in range(a.players):
                for by in range(a.players):
                    if who != by:
                        n, mean, worst, now, speed = pair_errors(rows, who, by, body)
                        check(n > 50 and mean < limit, "player %d in player %d's game (%s): path %.2f m on average, %.2f m at most; now %.2f m "
                              "away at %.1f m/s (%d samples)" % (who, by, body, mean, worst, now, speed, n))

        def walk(hold, seconds):
            for g in games:
                for k in hold:
                    g.send("key %s down" % k)
            time.sleep(seconds)
            for g in games:
                for k in hold:
                    g.send("key %s up" % k)

        pictures("1_standing")
        turn(games[0], EAST)
        time.sleep(1.5)
        print("   load of this computer: %.0f (with more than its cores the numbers below say little)" % os.getloadavg()[0] if hasattr(os, "getloadavg") else "")
        rec = Recorder(games)
        walk("W", 3)
        walk("WD", 0.7)
        for g in games:
            g.send("key W down")
            g.send("key Shift down")
        time.sleep(1.5)
        pictures("2_running")
        for g in games:
            g.send("press Space 150")
        time.sleep(1.5)
        for g in games:
            g.send("key Shift up")
            g.send("key W up")
        time.sleep(1.5)
        rows = rec.end()
        judge(rows, "foot", 0.25)
        gaits = {r["others"][0][4] for r in rows[1] if 0 in r["others"]}
        check({0, 6} <= {int(v) for v in gaits} or {0, 7} <= {int(v) for v in gaits}, "the host is seen standing and running (walk tasks used: %s)" % sorted(int(v) for v in gaits))

        games[0].send("trainer weapon 31 100")
        time.sleep(3)
        row = parse_net(games[1].send("net"))
        check(row["others"][0][5] == 31, "the host's new weapon arrives")
        pictures("3_armed")

        # every player in a car of its own
        for i, g in enumerate(games):
            go(g, i, 10.0)
        time.sleep(4)
        for g in games:
            turn(g, EAST)
        time.sleep(1)
        for i, g in enumerate(games):
            g.send("trainer veh %d drive" % (411, 560, 522, 415)[i % 4])
        time.sleep(5)
        pictures("4_in_cars")
        rec = Recorder(games)
        walk("W", 4)
        pictures("5_driving")
        walk("WA", 1.5)
        walk("W", 2)
        walk("S", 2)
        rows = rec.end()
        judge(rows, "car", 0.6)

        # the last guest goes, the host sees it go and stays alone in the end
        last = games[-1]
        last.send("net leave")
        time.sleep(1.5)
        row = parse_net(games[0].send("net"))
        check(a.players - 1 not in row["others"], "a guest that leaves is gone from the host's game")
        check("ok off" in last.send("net"), "and its own game goes on alone")
        for i, g in enumerate(games):
            check(g.send("trainer status").startswith("ok ped="), "game %d still runs" % i)
            print("   " + g.send("net").split(" t=")[0])
    finally:
        for g in games:
            g.close()
    print("%d failed" % len(check.fails))
    return 1 if check.fails else 0


if __name__ == "__main__":
    sys.exit(main())
