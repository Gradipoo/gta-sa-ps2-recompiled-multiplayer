#!/usr/bin/env python3
"""The races of multiplayer in the real game, hidden, with no mods folder: they are part of the game (docs/MULTIPLAYER.md "Races"; without a
game: tools/race_mod_check.py). `save` and --mod run the example folder examples/mods/multiplayer-race as a mod instead.

    python3 tools/race_live_check.py alone  --exe build/sa --iso GAME.iso --data EMPTY_FOLDER [--shots FOLDER]
    python3 tools/race_live_check.py tracks --exe ... (every ready-made track: is the ground there, at each checkpoint)
    python3 tools/race_live_check.py save   --exe ... (a mod's dot on the map is not in a saved game)
    python3 tools/race_live_check.py two    --exe ... (two games that race each other; the guest with SA_MODS=0; nothing is left afterwards)
    python3 tools/race_live_check.py keys   --exe ... (two games, one lap, driven to the finish by key presses only)
    python3 tools/race_live_check.py phone  --exe ... (one with fingers on the touch controls, one with a controller, in a phone's shape)

Except for `keys` the races are driven by a small script that slides the car from checkpoint to checkpoint. Exits non-zero when a check fails.
"""
import glob
import os
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402
from make_test_save import save_through_pad  # noqa: E402
from net_freeroam_check import CODE, PORT, in_world  # noqa: E402
from net_phone_check import Controller, Fingers  # noqa: E402
from net_play_check import together, waitFor  # noqa: E402

MOD = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "examples", "mods", "multiplayer-race")
NAME = os.path.basename(MOD)
MAP_ACTIVE = 0x6FF9C4
RADAR = 0x701F00
check = gamectl.Checks()
# slides the car along the race at about 45 m/s, a little above the street
SLIDE = ("SLIDING = true; thread(function() local r, t = require('race'), require('track'); while SLIDING do local n = (r.people[multiplayer.id() or 1] or {}).passed; "
         "local p = r.phase == 'racing' and n and t.point(r.track, n + 1); local c = player.vehicle(); if p and c then local x, y, z = vehicle.position(c); "
         "local d = math.max(0.01, t.flat({x=x,y=y}, p)); local s = math.min(1, 4.5 / d); vehicle.setPosition(c, x + (p.x-x)*s, y + (p.y-y)*s, z + (p.z+1.2-z)*s) end wait(100) end end)")


class Player:
    def __init__(self, g, name, shots):
        self.g, self.name, self.shots = g, name, shots

    def lua(self, code):
        r = self.g.send("lua exec %s %s" % (NAME, code))
        return r[3:] if r.startswith("ok ") else r

    def phase(self):
        return self.lua("return require('race').phase")

    def until(self, phase, seconds=40):
        return waitFor(lambda: self.phase() == phase, seconds)

    def press(self, *keys):
        for k in keys:
            self.g.send("press %s 150" % k)
            time.sleep(0.6)

    def picture(self, name):
        if self.shots:
            os.makedirs(self.shots, exist_ok=True)
            self.g.send("screenshot %s" % os.path.join(os.path.abspath(self.shots), "%s_%s.png" % (name, self.name)))

    def log(self):
        with open(self.g.log_path, errors="replace") as fh:
            return fh.read()

    def clean(self):
        if not there(self):
            return
        log, running = self.g.send("lua log %s" % NAME), self.g.send("lua list")
        check("errors=0" in running and " stopped" not in running, "%s: no error in the script" % self.name) or print(running, "\n", log)


def set_marker(p, x, y):
    """The player's own way: the pause menu's map, the crosshair, the target button."""
    g = p.g
    p.press("Escape")
    time.sleep(2)
    p.press("Enter")
    time.sleep(1.5)
    check(struct.unpack("<I", bytes.fromhex(g.send("peek 0x%x 4" % MAP_ACTIVE).split()[1]))[0] == 1, "the map is open")
    print("  ", g.send("mapcursor %.0f %.0f" % (x, y)))
    time.sleep(0.5)
    p.press("Ctrl")
    p.picture("marker")
    p.press("F")
    time.sleep(1)
    p.press("Escape")
    time.sleep(2)


def there(p):
    """Whether the races run in this game."""
    return NAME + " running" in p.g.send("lua list")


def connect_alone(p):
    """A host without guests: the races are there."""
    if not there(p):
        print("   ", p.g.send("net host 127.0.0.1:7791"))
        check(waitFor(lambda: there(p), 20), "hosting: the races are there")


def alone(p):
    os.makedirs(os.path.join(p.g.data, "races"), exist_ok=True)
    with open(os.path.join(p.g.data, "races", "settings.ini"), "w") as fh:
        fh.write("laps = 5\n")
    connect_alone(p)
    check(p.lua("return settings.get('laps'), settings.get('menu')") == "5 R", "the options: settings.ini in the races folder")
    check(p.lua("return game.api") == "0.7", "API 0.7")
    print("   map.road:", p.lua("local x, y, z = player.position() return x, y, z, map.road(x, y, z)"))
    check(p.lua("return map.marker()") in ("nil", ""), "no marker yet")
    x, y = [float(v) for v in p.lua("return player.position()").split()[:2]]
    set_marker(p, x - 500, y + 300)
    m = p.lua("return map.marker()").split()
    check(len(m) == 2 and abs(float(m[0]) - (x - 500)) < 15 and abs(float(m[1]) - (y + 300)) < 15, "map.marker is the marker of the pause menu's map: %s" % " ".join(m))
    p.press("R")
    time.sleep(0.5)
    p.picture("menu")
    p.press("Enter")
    check(p.until("countdown"), "on foot: a car, and the countdown")
    p.picture("countdown")
    a = p.lua("return player.position()")
    time.sleep(1)
    check(a == p.lua("return player.position()") or p.phase() == "racing", "the car is held")
    check(p.until("racing", 6), "GO")
    time.sleep(1.5)
    p.picture("go")
    print("   ", p.lua("local r = require('race') return #r.track.points, r.track.length"))
    a = [float(v) for v in p.lua("return player.position()").split()]
    p.g.send("key W down")
    time.sleep(4)
    p.picture("driving")
    p.g.send("key W up")
    b = [float(v) for v in p.lua("return player.position()").split()]
    check(abs(a[0] - b[0]) + abs(a[1] - b[1]) > 8,  # (nobody steers: the wall behind the crossing ends it)
          "the player drives: %.0f m" % (abs(a[0] - b[0]) + abs(a[1] - b[1])))
    passed = int(p.lua("return require('race').people[1].passed"))
    p.g.send("press Y 1300")
    time.sleep(3)
    d = p.lua("local r, t = require('race'), require('track') local x, y, z = player.position() local at = t.point(r.track, r.people[1].passed) or r.track.start return t.flat({x=x,y=y}, at), z - at.z, vehicle.health(player.vehicle())").split()
    check(float(d[0]) < 6 and -1 < float(d[1]) < 3, "held Yes: back at checkpoint %d (%s)" % (passed, " ".join(d)))
    p.lua("player.setHealth(0)")
    time.sleep(3)
    check(waitFor(lambda: p.lua("return player.isPlaying() and player.health() > 0 and player.vehicle() ~= nil") == "true", 60) and p.phase() == "racing", "after dying: in a car again, the race goes on")
    time.sleep(3)
    p.picture("after_dying")
    p.lua(SLIDE)
    check(p.until("finished", 120), "the finish")
    p.lua("SLIDING = false")
    time.sleep(0.5)
    p.picture("finish")
    print("   ", p.lua("return require('race').people[1].time"))
    p.press("N")
    check(p.phase() == "free", "the list is closed")
    if "mods" not in os.listdir(p.g.data) or not os.path.isdir(os.path.join(p.g.data, "mods", NAME)):
        return
    # a script that ends takes its dots along
    p.lua("B, C = map.addBlip(0, 0, 10), world.addCheckpoint(0, 0, 10)")
    p.g.send("lua reload %s" % NAME)
    time.sleep(1)
    check(p.phase() == "free", "a reload")


# where to steer: a point on the road 8 m and more ahead on the way to the next checkpoint; what it answers: the angle to it, the angle
# further on, the speed, the checkpoints passed. (The road is asked again when the checkpoint changes or the car has left it.)
DRIVER = ("function DRIVE() local r, t = require('race'), require('track') local me = r.people[multiplayer.id() or 1] local c = player.vehicle() "
          "if r.phase ~= 'racing' or not me or not c then return r.phase end local x, y, z = vehicle.position(c) local h, v = vehicle.heading(c), vehicle.speed(c) "
          "local function near() local b, d = 1, 1e9 for i, q in ipairs(WAY or {}) do local e = t.flat({x=x,y=y}, q) if e < d then b, d = i, e end end return b, d end "
          "local i, off = near() if WAYTO ~= me.passed or off > 15 then local p, q = t.point(r.track, me.passed + 1), t.point(r.track, me.passed + 2) "
          "WAY = map.route(x, y, z, p.x, p.y) or {p} if q then for _, o in ipairs(map.route(p.x, p.y, p.z, q.x, q.y) or {q}) do WAY[#WAY+1] = o end end WAYTO = me.passed i = near() end "
          "local function ahead(d) local at, k = {x=x,y=y}, i while WAY[k] do if t.flat(at, WAY[k]) > d then return WAY[k] end k = k + 1 end return WAY[#WAY] end "
          "local function turn(p) return (t.heading({x=x,y=y}, p) - h + 180) % 360 - 180 end "
          "return r.phase, turn(ahead(8 + v * 0.5)), turn(ahead(15 + v * 2)), v, me.passed end")


def driveByKeys(p, seconds):
    """This player drives with W, A, S, D and Y as a person does, until the race is over for them."""
    down, slow, until, resets = {}, None, time.time() + seconds, 0

    def key(k, on):
        if down.get(k, False) != on:
            down[k] = on
            p.g.send("key %s %s" % (k, "down" if on else "up"))
    p.lua(DRIVER)
    while time.time() < until:
        a = p.lua("return DRIVE()").split()
        if len(a) < 5:
            if a and a[0] == "finished":
                break
            time.sleep(0.3)
            continue
        now, later, v = float(a[1]), float(a[2]), float(a[3])
        want = 24 if abs(later) < 15 else 14 if abs(later) < 50 else 8
        key("A", now > 4)
        key("D", now < -4)
        key("W", v < want)
        key("S", v > want + 5)
        slow = None if v > 1.5 else slow or time.time()
        if slow and time.time() - slow > 4:
            for k in "WASD":
                key(k, False)
            p.g.send("press Y 1300")
            time.sleep(4)
            slow, resets = None, resets + 1
        time.sleep(0.03)
    for k in "WASD":
        key(k, False)
    return resets


def byKeys(p, q):
    """A whole race of one lap, driven by key presses only."""
    for o in (p, q):
        os.makedirs(os.path.join(o.g.data, "races"), exist_ok=True)
        with open(os.path.join(o.g.data, "races", "settings.ini"), "w") as fh:
            fh.write("laps = 1\n")
    connect_two(p, q)
    p.press("R", "Down", "Enter", "Enter", "Down", "Down", "Enter")  # Los Santos, the third: Market laps
    check(q.until("asked", 5), "asked")
    q.press("Y")
    check(waitFor(lambda: p.phase() == q.phase() == "racing", 50), "GO")
    together(lambda: p.picture("keys_start"), lambda: q.picture("keys_start"))
    done = {}
    together(lambda: done.update(p=driveByKeys(p, 400)), lambda: (time.sleep(1), done.update(q=driveByKeys(q, 400))))
    time.sleep(1)
    print("    back to a checkpoint:", done, "times:", p.lua(TIMES))
    check(p.lua(TIMES) == q.lua(TIMES) and "nil" not in p.lua(TIMES), "both drove to the finish by key presses, with the same times")
    together(lambda: p.picture("keys_results"), lambda: q.picture("keys_results"))


BACK, CROSS = 0x10, 0x1
PAD = {"up": 0x400, "down": 0x800, "left": 0x1000, "right": 0x2000}


def byPhone(p, q):
    """The host with fingers, the guest with a controller, both with a phone's picture: from the menu to the results, and a track."""
    for o in (p, q):
        o.g.send("touch screen 2400 1080 400")
    p.g.send("touch on")
    print("   ", q.g.send("pad2 on"))
    time.sleep(2)
    connect_two(p, q)

    def tap(button):
        at = ""
        for _ in range(30):
            at = p.g.send("lua button " + button)
            if at.startswith("ok"):
                break
            time.sleep(0.2)
        else:
            return check(False, "the button " + button)
        time.sleep(0.5)
        p.g.send("touch down 1 " + at[3:])
        time.sleep(0.1)
        p.g.send("touch up 1 " + at[3:])
        time.sleep(0.5)
        return True

    def hold(bits, seconds=0.15):
        q.g.send("pad2 hold %x" % bits)
        time.sleep(seconds)
        q.g.send("pad2 hold 0")
        time.sleep(0.5)

    def chord(what, seconds=0.15):
        q.g.send("pad2 hold %x" % BACK)
        time.sleep(0.15)
        hold(BACK | PAD[what], seconds)
    check(p.lua("return pad.device()") == "touch", "the host has touch controls: " + p.lua("return pad.device(), hud.finger()"))
    print("   ", p.g.send("touch")[:400])
    waitFor(lambda: p.lua("return pad.device()") == "touch", 5)
    time.sleep(3)
    p.picture("phone_free")
    ages = [int((p.g.send("lua button free menu").split() + ["0"] * 4)[3]) for _ in range(40)]
    check(ages[0] > 1000 and ages == sorted(ages), "the button is there without a break: %d to %d ms" % (ages[0], ages[-1]))
    p.g.send("mppage open")  # F2 > Multiplayer has a line for it
    time.sleep(1)
    p.picture("phone_page")
    check(Fingers(p.g).row("Race each other") and waitFor(lambda: p.lua("return ui.isOpen()") == "true", 5), "by finger from the Multiplayer page: the race menu")
    tap("Race close")
    tap("free menu")
    p.picture("phone_menu")
    tap("Race row 2")
    p.picture("phone_places")
    island = "San Fierro and country" if p.free else "Los Santos"  # free roam: a city the story has not opened yet
    tap("Ready-made tracks row %d" % (2 if p.free else 1))
    p.picture("phone_tracks")
    tap("%s row 3" % island)
    check(q.until("asked", 5), "by finger: menu, place, track; the guest is asked")
    check(q.lua("return pad.device()") == "pad", "the guest has a controller")
    together(lambda: p.picture("phone_asking"), lambda: q.picture("phone_asked"))
    radio = q.lua("return player.wanted()")
    chord("left")
    check(p.phase() == "asking" or p.phase() == "placing" or p.phase() == "countdown" or p.phase() == "racing", "the guest says no by controller: the host goes on alone (%s)" % p.phase())
    check(p.until("racing", 40), "the host races")
    time.sleep(1.5)
    p.picture("phone_racing_alone")
    tap("racing menu")
    tap("Race row 3")
    check(p.until("finished", 5), "left by finger")
    time.sleep(0.5)
    tap("results no")
    check(p.phase() == "free", "the results closed by finger")
    # now the guest asks
    stars = q.lua("return player.wanted()")
    chord("up")
    check(q.lua("return ui.isOpen()") == "true", "Select + up opens the menu (%s %s)" % (radio, stars))
    time.sleep(0.5)
    q.picture("phone_pad_menu")
    hold(PAD["down"])
    hold(CROSS)
    if p.free:
        hold(PAD["down"])
    hold(CROSS)
    hold(PAD["down"])
    hold(PAD["down"])
    hold(CROSS)
    check(p.until("asked", 5), "by controller: menu, place, track; the host is asked")
    together(lambda: p.picture("phone_asked"), lambda: q.picture("phone_asking"))
    tap("asked yes")
    check(waitFor(lambda: p.phase() == q.phase() == "racing", 50), "both race")
    time.sleep(2)
    together(lambda: p.picture("phone_racing"), lambda: q.picture("phone_racing"))
    p.g.send("touch down 2 @CROSS")  # drive a little
    q.g.send("pad2 hold 1")
    far = ("local r, t = require('race'), require('track') local x, y = player.position() local me = r.people[multiplayer.id()] "
           "return t.flat({x=x,y=y}, t.point(r.track, me.passed) or r.track.start)")
    check(waitFor(lambda: float(p.lua(far)) > 8 and float(q.lua(far)) > 8, 10), "the pedal on the screen and the controller's: %s m, %s m" % (p.lua(far), q.lua(far)))
    p.g.send("touch up 2 @CROSS")
    q.g.send("pad2 hold 0")
    p.g.send("touch down 2 @SQUARE")
    time.sleep(1.5)
    p.g.send("touch up 2 @SQUARE")
    waitFor(lambda: p.g.send("lua button racing back").startswith("ok"), 15)
    tap("racing back")
    radio = q.g.send("driveby")
    chord("right", 1.3)
    time.sleep(6)
    check(float(p.lua(far)) < 5 and float(q.lua(far)) < 5, "both back at the last checkpoint: %s m, %s m" % (p.lua(far), q.lua(far)))
    print("    radio and drive-by before and after Select + right:", radio[:120], "|", q.g.send("driveby")[:120])
    p.lua(SLIDE)
    q.lua(SLIDE)
    check(waitFor(lambda: p.lua("return require('race').over ~= nil") == q.lua("return require('race').over ~= nil") == "true", 180), "both finish")
    for o in (p, q):
        o.lua("SLIDING = false")
    time.sleep(0.5)
    print("    stars, interior, place:", *[o.lua("return player.wanted(), player.interior(), player.position()") for o in (p, q)], p.g.send("freeroam"), sep=" | ")
    check(p.lua("return player.wanted()") == q.lua("return player.wanted()") == "0", "no police")
    check(p.lua(TIMES) == q.lua(TIMES) and "nil" not in p.lua(TIMES), "with the same times: %s" % p.lua(TIMES))
    together(lambda: p.picture("phone_results"), lambda: q.picture("phone_results"))
    tap("results no")
    chord("left")
    check(p.phase() == q.phase() == "free", "the results closed by finger and by controller")
    waitFor(lambda: p.lua("return require('stage').busy() == nil") == "true", 60)
    tap("free menu")
    tap("Race row 4")
    tap("editing yes")
    p.picture("phone_editor")
    tap("editing menu")
    p.picture("phone_editor_menu")
    tap("Make a track close")
    tap("editing menu")
    tap("Make a track row 2")
    check(p.lua("return require('editor').on") == "false", "the track maker by finger")


def tracks(p):
    connect_alone(p)
    p.lua("player.setWanted(3)")
    time.sleep(1)
    p.picture("stars_before")  # (the panel of a race must lie below them)
    for n in [p.only] if p.only else range(1, int(p.lua("return #require('tracks')")) + 1):
        p.lua("require('menu').close() local r = require('race') r.leave() local t, road = require('tracks')[%d], {} "
              "for i = 2, #t do table.move(assert(map.route(t[i-1][1], t[i-1][2], nil, t[i][1], t[i][2])), i == 2 and 1 or 2, 1000, #road + 1, road) end "
              "T = require('track').from_road(road, t.closed) T.code = %d r.propose(T)" % (n, n))
        if not check(p.until("racing", 30), "track %d starts" % n):
            print(p.lua("return 1"), p.g.send("lua log %s" % NAME))
            continue
        # the road the race takes from its start line, as the streets go: is there room to get going
        straight = p.lua("local t = require('track') local s, e = T.start, T.points[1] local h = math.rad(s.h) local l = {{x = s.x + math.sin(h) * 14, y = s.y - math.cos(h) * 14, z = s.z}, s} "
                         "for i, q in ipairs(map.route(s.x, s.y, s.z, e.x, e.y)) do if i > 1 and t.flat(s, q) > 15 then l[#l + 1] = q end end l[#l + 1] = e return t.run(l, 25), t.run(l, 60), t.flat(s, e) // 1")
        print("    straight on from the start, bent at most 25 / 60 degrees, and the first checkpoint:", straight)
        check(int(straight.split()[1]) >= 100, "track %d: room to get going" % n)
        time.sleep(1.5)
        p.picture("track%d" % n)
        count = int(p.lua("return #T.points"))
        print("   ", count, "checkpoints,", p.lua("return T.length"), "m, start", p.lua("local x, y, z = player.position() return x - T.start.x, y - T.start.y, z - T.start.z"))
        off = []
        for k in range(1, count + 1):
            p.lua("local q = T.points[%d] game.native('LOAD_SCENE', q.x, q.y, q.z) vehicle.setPosition(player.vehicle(), q.x, q.y, q.z + 2) G = nil for _ = 1, 30 do "
                  "local g = world.groundZ(q.x, q.y, q.z + 4) if g ~= 0 and math.abs(g - q.z) < 8 then G = g - q.z break end wait(100) end" % k)
            g = p.lua("return G")
            if g == "nil" or abs(float(g)) > 1.5:
                off.append((k, g))
        check(not off, "track %d: the street is at the height of every checkpoint %s" % (n, off or ""))
        p.lua("require('race').leave()")
        time.sleep(1)


def save(p):
    """Two dots, then the game's own save: the one of a bare command is in use in the file, map.addBlip's is not."""
    p.lua("MINE, BARE = map.addBlip(1234.5, -876.25, 10), game.native('ADD_BLIP_FOR_COORD', 1111.5, -777.25, 10.0)")
    check("nil" not in p.lua("return MINE, BARE"), "two dots")
    h = int(p.lua("return MINE"))
    began = time.time()
    back = save_through_pad(p.g)
    for _ in range(4):  # ("Save Successful": OK)
        if back:
            break
        p.picture("after_saving")
        p.press("Return")
        time.sleep(3)
        back = " foot " in " %s " % p.g.send("ctx")
    check(back, "back in the game")
    files = [f for f in glob.glob(os.path.join(p.g.data, "mc0", gamectl.CARD_FOLDER, "*.b")) if os.path.getmtime(f) >= began]
    if not check(len(files) == 1, "the game saved"):
        return
    with open(files[0], "rb") as fh:
        data = fh.read()

    def in_use(x, y):  # the records of the radar as they are in the file (game/sa_addr.h kTrace*): the place at 8, the flags at 0x25
        at = data.find(struct.pack("<2f", x, y))
        return at >= 8 and bool(data[at - 8 + 0x25] & 2)
    check(in_use(1111.5, -777.25), "the bare dot is in the file: the file is read right")
    check(not in_use(1234.5, -876.25), "the mod's dot is not")
    check(bool(int(p.g.send("peek 0x%x 1" % (RADAR + (h & 0xFFFF) * 0x28 + 0x25)).split()[1], 16) & 2), "and it is on the map again")


TIMES = "local r = require('race') return r.people[1].time, r.people[2].time"


def connect_two(p, q):
    if not p.free:
        p.g.send("net host 127.0.0.1:7791")
        q.g.send("net join 127.0.0.1:7791")
    check(waitFor(lambda: p.lua("return require('race').has[2]") == "true" and q.lua("return require('race').has[1]") == "true", 30), "connected, and each knows that the other has the races")


def two(p, q):
    for o in (p, q):
        o.g.send("touch screen 1280 720")
        o.press("R")
        check(not there(o) and "road network" not in o.log(), "%s, not connected: no races, no road file" % o.name)
    connect_two(p, q)
    time.sleep(4.5)
    together(lambda: p.picture("hint"), lambda: q.picture("hint"))
    q.press("R", "Down", "Enter", "Enter")
    time.sleep(0.5)
    q.picture("tracks")
    q.press("Enter")  # the guest asks for Grove Street
    check(p.until("asked", 5), "the host is asked")
    together(lambda: p.picture("asked"), lambda: q.picture("asking"))
    p.press("Y")
    check(waitFor(lambda: p.phase() == q.phase() == "countdown", 40), "both stand at the start")
    time.sleep(1)
    together(lambda: p.picture("start"), lambda: q.picture("start"))
    check(waitFor(lambda: p.phase() == q.phase() == "racing", 8), "GO for both")
    d = p.lua("local a, b = multiplayer.player(1), multiplayer.player(2) return world.distance(a.x, a.y, a.z, b.x, b.y, b.z)")
    check(3 < float(d) < 8, "side by side: %s m" % d)
    q.lua(SLIDE)
    time.sleep(6)
    together(lambda: p.picture("behind"), lambda: q.picture("ahead"))
    for o in (p, q):
        o.lua("player.setWanted(3)")
    together(lambda: p.picture("stars"), lambda: q.picture("stars"))
    check(waitFor(lambda: p.lua("return player.wanted()") == "0", 5) and waitFor(lambda: q.lua("return player.wanted()") == "0", 5), "the stars are taken away")
    rank = "local l = require('race').standing(function(n) local o = multiplayer.player(n) return o and o.x, o and o.y end) return l[1].id, l[2].id"
    check(p.lua(rank).split() == q.lua(rank).split() == ["2", "1"], "both see the guest ahead")
    check(p.lua("return require('race').people[2].passed") != "0", "his checkpoints arrive")
    p.lua(SLIDE)
    check(waitFor(lambda: p.lua("return require('race').over ~= nil") == q.lua("return require('race').over ~= nil") == "true", 180), "both finish")
    time.sleep(0.3)
    together(lambda: p.picture("results"), lambda: q.picture("results"))
    check(p.lua(TIMES) == q.lua(TIMES) and "nil" not in p.lua(TIMES), "with the same times: %s" % p.lua(TIMES))
    for o in (p, q):
        o.lua("SLIDING = false")
        o.press("N")
    for o in (p, q):  # (who drove the car into something at 45 m/s may be at the hospital)
        check(waitFor(lambda: o.lua("return require('stage').busy() == nil") == "true", 60), "%s can race again" % o.name)
    # the host asks, the guest leaves in the middle
    p.press("R", "Down", "Enter", "Enter", "Enter")
    check(q.until("asked", 5), "another race, now the host's")
    q.press("Y")
    check(q.phase() != "asked", "the answer counts")
    check(waitFor(lambda: p.phase() == q.phase() == "racing", 50), "it runs") or print(p.phase(), q.phase(), q.lua("return player.position()"))
    q.g.send("net leave")
    check(waitFor(lambda: p.lua("return require('race').people[2].out") == "3", 20), "the guest leaves: out")
    check(p.phase() == q.phase() == "racing", "and both go on alone")
    print("   ", q.lua("local r = require('race') return r.owner, multiplayer.id(), r.people[1] ~= nil"))
    q.press("R", "Down", "Down", "Enter")  # leave the race: nothing is left in the game that is not connected
    time.sleep(1)
    q.press("N")
    check(waitFor(lambda: not there(q), 10), "the guest leaves the race: the races are gone")
    p.clean()
    p.lua("require('race').leave()")
    p.g.send("net leave")
    check(waitFor(lambda: not there(p), 10), "the host ends the game: gone too")
    for o in (p, q):
        o.press("R")
        check("no running mod" in o.lua("return 1") and not os.path.exists(os.path.join(o.g.data, "mods", NAME)), "%s: no trace, and no mod was installed" % o.name)
        check(os.path.isfile(os.path.join(o.g.data, "races", "save", "best.txt")), "%s: the best time is in the races folder" % o.name)


def main():
    what = sys.argv.pop(1) if len(sys.argv) > 1 and sys.argv[1] in ("alone", "tracks", "save", "two", "keys", "phone") else "alone"
    ap = gamectl.hidden_parser(__doc__, 47830, keep=True, save="outside")
    ap.add_argument("--shots", help="a folder for pictures")
    ap.add_argument("--free", action="store_true", help="phone, keys: both games started into free roam as the launcher does, and a race in San Fierro")
    ap.add_argument("--track", type=int, help="tracks: only this one")
    ap.add_argument("--mod", action="store_true", help="the example folder as a mod, not the races in the game")
    a = ap.parse_args()
    mods = [MOD] if a.mod or what == "save" else None
    both = {"SA_NET_FREEROAM": "1", "SA_NET_WAIT": "1", "SA_NET_CODE": CODE}
    start = [dict(both, SA_NET_HOST=str(PORT), SA_NET_PLAYERS="2"), dict(both, SA_NET_JOIN="127.0.0.1:%d" % PORT)] if a.free else [{}, {}]
    games = [gamectl.HiddenGame(a.exe, a.iso, a.data, a.port + i, keep=a.keep, prefix="race_%d_" % i, save=None if a.free else a.save, mods=mods, env=dict(start[i], **({"SA_MODS": "0"} if i else {}))) for i in range(2 if what in ("two", "keys", "phone") else 1)]
    try:
        if a.free:
            together(*[g.wait for g in games])
            check(all([in_world(g, 120) for g in games]), "both in the world, without a save or a key")
        else:
            together(*[g.boot for g in games])
        for g in games:
            g.run("trainer weather 1", "trainer time 12 0")
        people = [Player(g, n, a.shots) for g, n in zip(games, ("host", "guest"))]
        for p in people:
            p.only, p.free = a.track, a.free
        {"alone": alone, "tracks": tracks, "save": save, "two": two, "keys": byKeys, "phone": byPhone}[what](*people)
        for p in people:
            p.clean()
    finally:
        for g in games:
            g.close()
    print("%d failed" % len(check.fails))
    return 1 if check.fails else 0


if __name__ == "__main__":
    sys.exit(main())
