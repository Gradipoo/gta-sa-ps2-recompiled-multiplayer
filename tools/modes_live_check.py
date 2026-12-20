#!/usr/bin/env python3
"""The multiplayer modes of modes/ in two real games, hidden: capture the flag from the Multiplayer page to the results, the host with a keyboard,
the guest on a phone (docs/MULTIPLAYER_MODES.md; without a game and with up to eight players: tools/mode_check.py).

    python3 tools/modes_live_check.py --exe build/sa --iso GAME.iso --data EMPTY_FOLDER [--shots FOLDER]

Every ready place is walked from one base to the other. Exits non-zero when a check fails.
"""
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402
from net_fight_check import HAD  # noqa: E402
from net_play_check import page, together, waitFor  # noqa: E402
from race_live_check import Player  # noqa: E402

check = gamectl.Checks()
NAME = "capture-the-flag"
# on foot along the streets from one base to the other: the key W, and the direction of the next point of the way
WALK = ("WALKED = nil thread(function() local s = require('lib/round').state local way = map.route(s.bx1, s.by1, s.bz1, s.bx2, s.by2, s.bz2) "
        "or map.route(s.bx2, s.by2, s.bz2, s.bx1, s.by1, s.bz1) if not way then WALKED = 'no way' return end "
        "local n, from, long = 1, game.ms(), 0 for i = 2, #way do long = long + require('lib/way').flat(way[i - 1], way[i]) end "
        "player.teleport(way[1].x, way[1].y, way[1].z + 1) wait(500) "
        "while n <= #way and game.ms() - from < 90000 do local x, y, z = player.position() local p = way[n] "
        "if require('lib/way').flat({x = x, y = y}, p) < 4 then n = n + 1 else player.setHeading(require('lib/way').heading({x = x, y = y}, p)) "
        "game.native('SET_CAMERA_BEHIND_PLAYER') end wait(100) end WALKED = (n > #way and 'arrived' or 'stuck at ' .. n .. ' of ' .. #way) .. ' after ' .. (game.ms() - from) // 1000 .. ' s, ' .. long // 1 .. ' m' end)")


# two places in the streets around a base, about 9 m apart: one to look from (a little past the other one), one for the carrier
SEE = ("local w, l, best = require('lib/way'), require('lib/mode').streets(%f, %f, %f, 30, 4), 99 for i, a in ipairs(l) do for j, b in ipairs(l) do local d = math.abs(w.flat(a, b) - 9) "
       "if i ~= j and d < best then best, FROM, TO = d, a, b end end end player.teleport(FROM.x, FROM.y, FROM.z + 1) player.setHeading(w.heading(FROM, TO) + 14) game.native('SET_CAMERA_BEHIND_PLAYER')")


class Guest(Player):
    script = NAME

    def phase(self):
        return self.lua("return require('lib/round').phase")

    def state(self, *names):
        return [float(v) for v in self.lua("local s = require('lib/round').state return " + ", ".join("s." + n for n in names)).split()]

    def flags(self):
        return self.lua("local s = require('lib/round').state return s.flag1, s.flag2, s.points1, s.points2")

    def put(self, x, y, z):
        self.lua("player.teleport(%f, %f, %f)" % (x, y, z + 1))

    def base(self, team):
        return self.state("bx%d" % team, "by%d" % team, "bz%d" % team)

    def team(self):
        return int(self.lua("local r = require('lib/round') return r.people[r.me].team"))

    def loaded(self):
        return NAME + " running" in self.g.send("lua list")

    def tap(self, button):
        if not check(waitFor(lambda: self.g.send("lua button " + button).startswith("ok"), 8, 0.2), "%s sees the button %r" % (self.name, button)):
            return
        time.sleep(0.5)  # what has only just appeared cannot be tapped
        at = " ".join(self.g.send("lua button " + button).split()[1:3])
        self.g.send("touch down 1 " + at)
        time.sleep(0.1)
        self.g.send("touch up 1 " + at)
        time.sleep(0.5)

    def place(self):
        return [float(v) for v in self.lua("return player.position()").split()[:3]]

    def clean(self):
        log, running = self.g.send("lua log"), self.g.send("lua list")
        check("errors=0" in running and not re.search("errors=[1-9]| stopped", running) and "referee:" not in log and "draw:" not in log, "%s: no error in the scripts" % self.name) or print(running, "\n", log)


def giveThings(o, money):
    """something of their own, to be found again afterwards (through the races' script: the mode sleeps)"""
    say = lambda code: o.g.send("lua exec multiplayer-race " + code)  # noqa: E731
    say("player.giveWeapon(5, 1) player.giveWeapon(22, 41) player.addMoney(%d) player.setHealth(88)" % money)
    time.sleep(0.6)
    o.had, o.stood = say(HAD), [float(v) for v in say("return player.position()").split()[1:4]]


def back(o):
    say = lambda code: o.g.send("lua exec multiplayer-race " + code)  # noqa: E731
    ok = waitFor(lambda: say("return multiplayer.fighting(), multiplayer.current()").startswith("ok false nil"), 30)
    time.sleep(2)
    here = [float(v) for v in say("return player.position()").split()[1:4]]
    check(ok and say(HAD) == o.had and sum(abs(a - b) for a, b in zip(here, o.stood)) < 3, "%s has everything back: %s at %s" % (o.name, say(HAD), here)) or print("    before:", o.had, o.stood)


def captureTheFlag(p, q, port):
    p.g.send("touch screen 1280 720")
    q.g.send("touch screen 2400 1080 400")
    q.g.send("touch on")
    print("   ", p.g.send("net host 127.0.0.1:%d" % port))
    q.g.send("net join 127.0.0.1:%d" % port)
    check(waitFor(lambda: all("multiplayer-race running" in o.g.send("lua list") for o in (p, q)), 40), "connected")
    waitFor(lambda: p.g.send("lua exec multiplayer-race return #multiplayer.players()") == "ok 2", 30)
    check(not p.loaded() and not q.loaded(), "the mode sleeps: no script runs")
    time.sleep(5)
    giveThings(p, 1234)
    giveThings(q, 77)
    p.g.send("mppage open")
    q.g.send("mppage open")
    for o in (p, q):  # the line below says who made it
        page(o.g, "Race, fight and more")
        o.g.send("mppage sel " + re.search(r"(\d+) Capture the flag", o.g.send("mppage state")).group(1))
    time.sleep(1.5)
    together(lambda: p.picture("page"), lambda: q.picture("page"))
    rows = p.g.send("mppage state")
    check("Capture the flag" in rows, "the page lists it")
    time.sleep(1)
    q.g.send("mppage close")
    page(p.g, "Capture the flag")
    check(waitFor(p.loaded, 5), "picked: it runs now")
    check(waitFor(lambda: p.lua("return ui.isOpen()") == "true", 5), "its menu is there")
    time.sleep(0.5)
    p.picture("menu")
    time.sleep(1)
    p.press("Enter")
    check(q.until("asked", 8), "the invitation wakes it in the other game, which asks")
    together(lambda: p.picture("asking"), lambda: q.picture("asked"))
    time.sleep(1)
    q.tap("mode asked yes")
    if not check(waitFor(lambda: p.phase() == q.phase() == "playing", 60), "both play: %s %s" % (p.phase(), q.phase())):
        return
    time.sleep(1.5)
    together(lambda: p.picture("start"), lambda: q.picture("start"))
    check({p.team(), q.team()} == {1, 2}, "one in each team")
    for o in (p, q):
        b, here = o.base(o.team()), o.place()
        check(abs(b[0] - here[0]) + abs(b[1] - here[1]) < 50, "%s stands at their own base" % o.name)
    time.sleep(1)
    a, b = p.base(1), p.base(2)
    print("    the bases: %s %s, %.0f m apart" % (a, b, ((a[0] - b[0]) ** 2 + (a[1] - b[1]) ** 2) ** 0.5))
    other, own = q.base(p.team()), q.base(q.team())
    # the phone looks at the flag from a few metres, then takes it
    q.lua("player.teleport(%f, %f, %f) player.setHeading(require('lib/way').heading({x = %f, y = %f}, {x = %f, y = %f})) game.native('SET_CAMERA_BEHIND_PLAYER')"
          % (other[0] + 9, other[1], other[2] + 1, other[0] + 9, other[1], other[0], other[1]))
    time.sleep(1.5)
    q.picture("their_flag")
    time.sleep(1)
    q.put(*other)
    mine = "flag%d" % p.team()
    number = lambda o: float(o.lua("return multiplayer.id()"))  # noqa: E731
    check(waitFor(lambda: p.state(mine) == q.state(mine) == [number(q)], 5), "touched: the guest has it in both games")
    p.lua(SEE % tuple(other))
    q.put(*[float(v) for v in p.lua("return TO.x, TO.y, TO.z").split()])
    q.lua("player.setHeading(%s) game.native('SET_CAMERA_BEHIND_PLAYER')" % p.lua("return player.heading() + 150"))
    time.sleep(1.5)
    together(lambda: p.picture("carrier"), lambda: q.picture("carrying"))
    time.sleep(1)
    q.tap("mode no")
    check(waitFor(lambda: p.state(mine) == [9.0], 5), "dropped with the button")
    time.sleep(0.5)
    p.picture("on_the_ground")
    time.sleep(1)
    lies = p.state(*[k + str(p.team()) for k in "xyz"])
    p.put(*lies)
    check(waitFor(lambda: q.state(mine) == [0.0], 6), "touched by its own team: home again")
    p.put(other[0], other[1] - 20, other[2])
    time.sleep(3)
    for n in (1, 2, 3):
        q.put(*other)
        waitFor(lambda: q.state(mine) == [number(q)], 5)
        q.put(*own)
        check(waitFor(lambda: p.state("points%d" % q.team()) == [float(n)], 6), "point %d, the host reads it" % n)
        if n == 1:
            time.sleep(0.4)
            together(lambda: p.picture("point"), lambda: q.picture("point"))
            time.sleep(1)
    check(p.until("over", 6) and q.until("over", 6), "three points: it is over")
    time.sleep(1.2)
    together(lambda: p.picture("results"), lambda: q.picture("results"))
    together(lambda: back(p), lambda: back(q))
    for o in (p, q):
        o.clean()
        o.lua("require('lib/round').leave()")
    check(waitFor(lambda: not p.loaded() and not q.loaded(), 15), "nobody plays it: it is asleep again")


def onFoot(p, q):
    """The ready places: the ground at every place to stand, and the way between the bases on foot."""
    for n in (1, 2, 3):
        p.g.send("mppage open")
        time.sleep(1)
        page(p.g, "Capture the flag")
        waitFor(lambda: p.loaded() and p.lua("return ui.isOpen()") == "true", 8)
        p.lua("require('lib/menu').close() settings.set('place', %d) settings.set('arms', 4)" % (n + 1))
        time.sleep(0.8)
        p.lua("thread(function() local x, y, z = player.position() local r = require('lib/round') r.propose({1, 1, 4, %d}, %d, 4, x, y, z - 1) end)" % (n + 1, n))
        check(q.until("asked", 8), "place %d" % n)
        q.tap("mode asked yes")
        if not check(waitFor(lambda: p.phase() == q.phase() == "playing", 60), "both are there"):
            return
        time.sleep(1.5)
        p.picture("place%d" % n)
        a, b = p.base(1), p.base(2)
        print("    bases %s %s" % (a, b))
        off = []
        for team in (1, 2):
            p.lua("L = require('lib/mode').streets(%f, %f, %f, 30, 4)" % tuple(p.base(team)))
            count = int(p.lua("return #L"))
            check(count >= 4, "base %d: %d places to stand" % (team, count))
            for k in range(1, count + 1):
                p.lua("player.teleport(L[%d].x, L[%d].y, L[%d].z + 1)" % (k, k, k))
                time.sleep(0.8)
                v = [float(u) for u in p.lua("local x, y, z = player.position() return z - L[%d].z, world.groundZ(x, y, z + 1) - L[%d].z" % (k, k)).split()]
                if not (0.3 < v[0] - v[1] < 1.6 and abs(v[1]) < 3):
                    off.append((team, k, v))
        check(not off, "ground under all of them %s" % (off or ""))
        p.lua(WALK)
        p.g.send("key W down")
        waitFor(lambda: p.lua("return WALKED ~= nil") == "true", 100, 1)
        p.g.send("key W up")
        said = p.lua("return WALKED")
        check(said.startswith("arrived"), "on foot from base to base: " + said)
        p.lua("require('lib/round').cancel()")
        waitFor(lambda: p.phase() == "over", 5)
        waitFor(lambda: p.lua("return multiplayer.fighting()") == q.lua("return multiplayer.fighting()") == "false", 30)
        time.sleep(1)
        for o in (p, q):
            o.lua("require('lib/round').leave()")
        time.sleep(1)


def main():
    ap = gamectl.hidden_parser(__doc__, 48600, keep=True, save="outside")
    ap.add_argument("--shots", help="a folder for pictures")
    ap.add_argument("--short", action="store_true", help="without the way on foot at every ready place")
    a = ap.parse_args()
    games = [gamectl.HiddenGame(a.exe, a.iso, a.data, a.port + i, keep=a.keep, prefix="mode_%d_" % i, save=a.save, env={"SA_MODS": "0"}) for i in range(2)]
    try:
        together(*[g.boot for g in games])
        for g in games:
            g.run("trainer weather 1", "trainer time 12 0")
        p, q = Guest(games[0], "host", a.shots), Guest(games[1], "guest", a.shots)
        captureTheFlag(p, q, a.port + 50)
        if not a.short:
            onFoot(p, q)
    finally:
        for g in games:
            g.close()
    print("%d failed" % len(check.fails))
    return 1 if check.fails else 0


if __name__ == "__main__":
    sys.exit(main())
