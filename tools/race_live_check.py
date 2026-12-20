#!/usr/bin/env python3
"""The races of multiplayer in the real game, hidden, with no mods folder: they are part of the game (docs/MULTIPLAYER.md "Races"; without a
game: tools/race_mod_check.py). `save` and --mod run the example folder examples/mods/multiplayer-race as a mod instead.

    python3 tools/race_live_check.py alone  --exe build/sa --iso GAME.iso --data EMPTY_FOLDER [--shots FOLDER]
    python3 tools/race_live_check.py tracks --exe ... (every ready-made track: is the ground there, at each checkpoint)
    python3 tools/race_live_check.py save   --exe ... (a mod's dot on the map is not in a saved game)
    python3 tools/race_live_check.py two    --exe ... (two games that race each other; the guest with SA_MODS=0; nothing is left afterwards)
    python3 tools/race_live_check.py keys   --exe ... (two games, one lap, driven to the finish by key presses only)
    python3 tools/race_live_check.py phone  --exe ... (one with fingers on the touch controls, one with a controller, in a phone's shape)
    python3 tools/race_live_check.py words  --exe ... (pictures of every screen in German and Turkish, on a computer and on a phone, with eight names)
    python3 tools/race_live_check.py ghosts --exe ... (who is home first: a ghost, watching, and each way out; ghosts4: four games)
    python3 tools/race_live_check.py own    --exe ... (the same car for three: the default, a change, the mountain's bike, a wreck; afterwards everybody's own car and place)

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
from net_harm_check import Shooter, UZI  # noqa: E402
from net_phone_check import Controller, Fingers  # noqa: E402
from net_play_check import together, waitFor  # noqa: E402

MOD = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "examples", "mods", "multiplayer-race")
NAME = os.path.basename(MOD)
MAP_ACTIVE = 0x6FF9C4
RADAR = 0x701F00
LINE = "127.0.0.1:7791"  # the games' own connection (--line)
check = gamectl.Checks()
# slides the car along the race at about 45 m/s, a little above the street
SLIDE = ("SLIDING = true; thread(function() local r, t = require('race'), require('track'); while SLIDING do local n = (r.people[multiplayer.id() or 1] or {}).passed; "
         "local p = r.phase == 'racing' and n and t.point(r.track, n + 1); local c = player.vehicle(); if p and c then local x, y, z = vehicle.position(c); "
         "local d = math.max(0.01, t.flat({x=x,y=y}, p)); local s = math.min(1, 4.5 / d); vehicle.setPosition(c, x + (p.x-x)*s, y + (p.y-y)*s, z + (p.z+1.2-z)*s) end wait(100) end end)")


class Player:
    script = NAME  # whose Lua state lua() asks

    def __init__(self, g, name, shots):
        self.g, self.name, self.shots, self.drawn = g, name, shots, 0

    def lua(self, code):
        r = self.g.send("lua exec %s %s" % (self.script, code))
        return r[3:] if r.startswith("ok ") else r

    def phase(self):
        return self.lua("return require('race').phase")

    def until(self, phase, seconds=40):
        return waitFor(lambda: self.phase() == phase, seconds)

    def press(self, *keys):
        time.sleep(max(0, self.drawn + 1 - time.time()))  # (a press in the moment of a large picture can get lost)
        for k in keys:
            self.g.send("press %s 150" % k)
            time.sleep(0.6)

    def picture(self, name):
        if self.shots:
            os.makedirs(self.shots, exist_ok=True)
            self.g.send("screenshot %s" % os.path.join(os.path.abspath(self.shots), "%s_%s.png" % (name, self.name)))
            self.drawn = time.time()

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
        print("   ", p.g.send("net host " + LINE))
        check(waitFor(lambda: there(p), 20), "hosting: the races are there")


def alone(p):
    os.makedirs(os.path.join(p.g.data, "races"), exist_ok=True)
    with open(os.path.join(p.g.data, "races", "settings.ini"), "w") as fh:
        fh.write("laps = 5\n")
    connect_alone(p)
    check(p.lua("return settings.get('laps'), settings.get('menu')") == "5 R", "the options: settings.ini in the races folder")
    check(p.lua("return game.api") == "0.9", "API 0.9")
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


BACK, CROSS, TRIANGLE = 0x10, 0x1, 0x8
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
    check(p.g.send("lua button free menu").startswith("err"), "no button of the races on the screen while nobody races")
    p.g.send("mppage open")  # F2 > Multiplayer has a line for it
    time.sleep(1)
    p.picture("phone_page")
    check(Fingers(p.g).row("Race each other") and waitFor(lambda: p.lua("return ui.isOpen()") == "true", 5), "by finger from the Multiplayer page: the race menu")
    p.picture("phone_menu")
    tap("Race row 2")
    p.picture("phone_places")
    island = "San Fierro and country" if p.free else "Los Santos"  # free roam: a city the story has not opened yet
    tap("Ready-made tracks row %d" % (2 if p.free else 1))
    p.picture("phone_tracks")
    tap("%s row 3" % island)
    check(p.phase() == "free" and p.lua("return ui.isOpen()") == "true", "a tap on a track shows its map, nothing starts")
    p.picture("phone_track")
    tap("%s go" % island)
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
    keys = "return require('screen').key('yes')"
    by_pad = q.lua(keys)
    q.press("Left Shift")  # the same player, another device: the words follow
    by_key = q.lua("return pad.device(), require('screen').key('yes')")
    q.picture("phone_racing_keyboard")
    hold(PAD["down"])
    check(by_key == "keyboard [Y]" and q.lua(keys) == by_pad != "[Y]", "the key on a keyboard, the buttons on a controller, changed in the race: %s, %s" % (by_key, by_pad))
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
    p.g.send("mppage open")
    time.sleep(1)
    Fingers(p.g).row("Race each other")
    waitFor(lambda: p.lua("return ui.isOpen()") == "true", 5)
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
        time.sleep(0.5)
        home(p)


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
        p.g.send("net host " + LINE)
        q.g.send("net join " + LINE)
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

PAID = "return player.money()"
PEOPLE, PERSON_SIZE, VEHICLES, VEHICLE_SIZE = 0x66B918, 0x810, 0x66B91C, 0xA80  # the pools (game/sa_addr.h kPedPoolPtr, kVehPoolPtr)
GHOST = "return multiplayer.watching() or -1"


EIGHT = ("local r = require('race') for n, name in pairs({[3]='Maximilian_07',[4]='Ayse',[5]='xX_SweetRider_Xx',[6]='Jo',[7]='Francisca',[8]='GroveStreet4Life'}) do "
         "r.people[n] = r.people[n] or { passed = 0, ms = 0, name = name } end")
HOME = "thread(function() local r = require('race') while r.phase == 'racing' and not r.passed() do wait(30) end end)"


def words(p, q):
    """Every screen of a race in German and Turkish: the host at a computer, the guest on a phone; who is home first changes."""
    p.g.send("touch screen 1280 720")
    q.g.send("touch screen 2400 1080 400")
    q.g.send("touch on")
    connect_two(p, q)
    both = lambda name: together(lambda: p.picture(name), lambda: q.picture(name))
    for lang, first in (("de", p), ("tr", q), ("de", q), ("tr", p)):
        for o in (p, q):
            o.g.send("i18n lang %s" % lang)
            check(o.lua("return game.language()") == lang, "%s: the menus speak %s" % (o.name, lang))
            check(waitFor(lambda: o.lua("return require('stage').busy() == nil") == "true", 60), "%s can race" % o.name)
        tag = "%s_%s" % (lang, "pc_first" if first is p else "phone_first")
        time.sleep(1)
        menu = lambda o: o.lua("require('screen').tap.menu()")
        if first is p:
            together(lambda: menu(p), lambda: menu(q))
            time.sleep(1)
            both(tag + "_menu")
            q.lua("require('menu').close()")
            p.press("Down", "Enter", "Enter")
            p.picture(tag + "_tracks")
            time.sleep(1)  # (a press in the moment of a large picture can get lost)
            p.press("Enter")
            maker, other = p, q
        else:
            q.lua("require('menu').close()")
            q.lua("require('race').propose((function() local t = require('track') local w = require('tracks')[4] local road = map.route(w[1][1], w[1][2], nil, w[2][1], w[2][2]) local x = t.from_road(road) x.code = 4 return x end)())")
            maker, other = q, p
        check(other.until("asked", 5), "asked")
        time.sleep(0.6)
        both(tag + "_asked")
        other.lua("require('screen').tap.yes()")
        check(waitFor(lambda: p.phase() == q.phase() == "countdown", 40), "at the start")
        both(tag + "_countdown")
        check(waitFor(lambda: p.phase() == q.phase() == "racing", 8), "GO")
        for o in (p, q):
            o.lua(EIGHT)
        time.sleep(1.2)
        both(tag + "_racing")
        if first is p:
            for shape in ("960 720", "2560 1080"):
                p.g.send("touch screen " + shape)
                time.sleep(0.7)
                p.picture("%s_racing_%s" % (tag, shape.replace(" ", "x")))
            p.g.send("touch screen 1280 720")
        for o in (p, q):
            o.lua("require('race').first = game.ms() - 60000")
        time.sleep(0.5)
        both(tag + "_last_call")
        time.sleep(24)  # (faster than 120 m/s is not believed)
        first.lua(HOME)
        check(first.until("finished", 10), "%s is home" % first.name)
        time.sleep(0.6)
        first.picture(tag + "_results")
        time.sleep(5)
        both(tag + "_watching")
        first.lua("require('watch').switch()")
        time.sleep(1.5)
        first.picture(tag + "_own_car")
        for o in (p, q):
            o.lua("local r = require('race') for n = 3, 8 do if n < 6 then r.people[n].time = 60000 + n * 1234 else r.people[n].out = n - 5 end end")
        last = q if first is p else p
        last.lua(HOME)
        check(waitFor(lambda: p.lua("return require('race').over ~= nil") == q.lua("return require('race').over ~= nil") == "true", 60), "over")
        time.sleep(1)
        both(tag + "_results_all")
        for o in (p, q):
            o.lua("require('race').leave()")


def watchOf(o):
    """What the engine says: phase, who, ghost; what touches and is drawn (the person, the car)."""
    r = o.g.send("net")
    at = r.find(" watch=")
    if at < 0:
        return None
    f = r[at:].split()
    return [int(v) for v in f[0][6:].split(",")] + [int(v) for v in f[1][5:].split(",")]


def at(o):
    """The player's place, also when no script runs."""
    def words(a, n):
        return struct.unpack("<%dI" % n, bytes.fromhex(o.g.send("peek 0x%x %d" % (a, 4 * n)).split()[1]))
    ped = words(0x7095D0, 1)[0]
    o.flags = [words(ped + 0x1C, 1)[0] & 0x81]
    car = words(ped + 0x5CC, 1)[0]
    if 0x100000 < car < 0xA000000:
        o.flags.append(words(car + 0x1C, 1)[0] & 0x81)
    matrix = words(ped + 0x14, 1)[0]
    return struct.unpack("<3f", bytes.fromhex(o.g.send("peek 0x%x 12" % (matrix + 0x30)).split()[1]))


def inWorld(o):
    """How many cars and people are in this player's game, and how many of them the game made for the streets (kVehMadeBy, kPedMadeBy)."""
    def words(a, n):
        return struct.unpack("<%dI" % n, bytes.fromhex(o.g.send("peek 0x%x %d" % (a, 4 * n)).split()[1]))
    out = []
    own = words(words(0x7095D0, 1)[0] + 0x5CC, 1)[0]  # (the player's car is one of the game's too)
    for pool, stride, by in ((VEHICLES, VEHICLE_SIZE, 0x4AC), (PEOPLE, PERSON_SIZE, 0x4BC)):
        first, flags, size = words(words(pool, 1)[0], 3)
        used = [k for k, f in enumerate(bytes.fromhex(o.g.send("peek 0x%x %d" % (flags, size)).split()[1])) if not f & 0x80]
        used = [first + k * stride for k in used]
        made = [int(o.g.send("peek 0x%x 1" % (e + by)).split()[1], 16) if e != own else 0 for e in used]
        out += [len(used), sum(m in (1, 3) for m in made)]
    return out


def streets(o, empty, what, seconds=20):
    """The streets of this player's game are empty, or the game fills them."""
    now = []

    def right():
        now[:] = inWorld(o)
        return now[1] + now[3] == 0 if empty else now[0] + now[2] >= 13  # (more than four players and their cars; of players near each other one game makes the traffic, the others copy it)
    check(waitFor(right, seconds), "%s: %s has %s: %d cars (%d of the streets), %d people (%d)" % (what, o.name, "empty streets" if empty else "traffic", *now))


def whole(o, what, seconds=12):
    """Nothing is left of watching: not away, seen, solid, the buttons work, the camera is the game's, on the ground."""
    ok = waitFor(lambda: (watchOf(o) or [0])[0] == 0, seconds)
    time.sleep(1.5)
    w = watchOf(o)
    if w is None:  # no session any more: what the world says
        at(o)
        w = [0, -2, 0] + [(f & 1) + (f >> 7) * 2 for f in (o.flags + [0x81])[:2]]
    if there(o):
        z = o.lua("local x, y, z = player.position() return z - (world.groundZ(x, y, z + 1) or 0)")
        free = o.lua("return player.isPlaying()")
    else:
        z, free = "0", "true"  # (the races have ended themselves)
    check(ok and w[2] == 0 and (w[3], w[4]) in ((3, -1), (2, 3)) and -0.5 < float(z) < 3 and free == "true", "%s: %s is whole again: %s, %s m above the ground" % (what, o.name, w, z))
    here = at(o)
    o.g.send("key W down")
    time.sleep(2.5)
    o.g.send("key W up")
    far = sum(abs(u - v) for u, v in zip(here[:2], at(o)[:2]))
    check(far > 1.0, "%s: %s moves by key again (%.1f m)" % (what, o.name, far))


def home(o, seconds=60):
    """The race is over for this player, and they are back at their own place."""
    return waitFor(lambda: o.phase() == "free" and o.lua("return not require('stage').kept() and require('stage').busy() == nil") == "true", seconds)


def kinds(o):
    """The model of every car that is in this player's game."""
    def words(a, n):
        return struct.unpack("<%dI" % n, bytes.fromhex(o.g.send("peek 0x%x %d" % (a, 4 * n)).split()[1]))
    first, flags, size = words(words(VEHICLES, 1)[0], 3)
    used = [k for k, f in enumerate(bytes.fromhex(o.g.send("peek 0x%x %d" % (flags, size)).split()[1])) if not f & 0x80]
    return [struct.unpack("<H", bytes.fromhex(o.g.send("peek 0x%x 2" % (first + k * VEHICLE_SIZE + 0x22)).split()[1]))[0] for k in used]


MINE = ("return thread(function() local x, y, z = map.road(%f, %f, 13) player.teleport(x, y, z + 1) wait(1500) OWN = world.spawnVehicle(%d, x, y, world.groundZ(x, y, z + 3) + 1, 30) "
        "vehicle.setColours(OWN, 3, 3) vehicle.enter(OWN) world.releaseVehicle(OWN) vehicle.setHealth(OWN, 870) end) and 1")
PLACE = "local x, y, z = player.position() return x, y, z"
TUNED = ("return thread(function() local n = game.native for _, p in ipairs{1010, 1079} do n('REQUEST_VEHICLE_MOD', p) repeat wait(50) until n('HAS_VEHICLE_MOD_LOADED', p) n('ADD_VEHICLE_MOD', OWN, p) end "
         "n('GIVE_VEHICLE_PAINTJOB', OWN, 1) end) and 1")
LOOK = ("local l = {vehicle.colours(OWN)} l[3] = game.native('GET_CURRENT_VEHICLE_PAINTJOB', OWN) for s = 0, 16 do local p = game.native('GET_CURRENT_CAR_MOD', OWN, s) if p ~= -1 then l[#l + 1] = s .. ':' .. tostring(p) end end "
        "return table.unpack(l)")
STATE = "return vehicle.model(OWN), vehicle.health(OWN), vehicle.position(OWN)"


def far(a, b):
    return sum((float(u) - float(v)) ** 2 for u, v in zip(a, b)) ** 0.5


def own(*people):
    """Everybody drives the same; the host has a car, the guest has got out of his, the third is on foot; and it is all there afterwards."""
    p, q, r = people
    p.g.send("net host " + LINE)
    for o in (q, r):
        o.g.send("net join " + LINE)
    check(waitFor(lambda: all(o.lua("local n = 0 for _ in pairs(require('race').has) do n = n + 1 end return n") == "2" for o in people), 60), "connected")
    x, y, z = [float(v) for v in p.lua(PLACE).split()]
    print("    the host:", x, y, z, p.lua(MINE % (x, y, 562)))
    print("    the guest:", q.lua(MINE % (x + 60, y, 475)))
    r.lua("player.teleport(%f, %f, %f)" % (x + 4, y + 4, z + 0.5))
    time.sleep(6)
    p.lua(TUNED)
    time.sleep(1.5)
    tuned = p.lua(LOOK)
    check(" 1 " in tuned and ":1010" in tuned and ":1079" in tuned, "the host's car has nitro, wheels and a paint job: " + tuned)
    q.lua("local x, y, z = player.position() game.native('WARP_CHAR_FROM_CAR_TO_COORD', player.ped(), x + 3, y, z)")
    time.sleep(3)
    before = {o: (o.lua(PLACE).split(), o.lua(STATE).split() if o is not r else None) for o in people}
    for o in people:
        print("   ", o.name, before[o], sorted(kinds(o)))
        o.picture("own_before")
    check(p.lua("return player.vehicle() == OWN") == "true" and q.lua("return player.vehicle()") in ("nil", ""), "the host in his car, the guest beside his")
    models = lambda who=people: [o.lua("return vehicle.model(player.vehicle())") for o in who]
    three = lambda f: together(*[lambda o=o: f(o) for o in people])

    p.press("R", "Down", "Enter", "Enter", "Enter")
    check(q.until("asked", 5) and r.until("asked", 5), "asked")
    three(lambda o: o.picture("own_default"))
    check([o.lua("return require('race').car") for o in people] == ["560"] * 3, "a car is set, the same for all")
    q.press("Y")
    p.press("R", "Down", "Down")
    p.picture("own_kinds")
    p.press("Enter", "Down")
    p.picture("own_cars")
    p.press("Enter")
    time.sleep(0.4)
    three(lambda o: o.picture("own_changed"))
    check([o.lua("return require('race').car") for o in people] == ["603"] * 3, "changed to a Phoenix before the start, all know it")
    r.press("Y")
    check(waitFor(lambda: all(o.phase() == "countdown" for o in people), 60), "all at the start: " + " ".join(o.phase() for o in people))
    check(models() == ["603"] * 3, "three times the same car: %s" % models())
    three(lambda o: o.picture("own_start"))
    for o in (p, q):
        s = o.lua(STATE).split()
        check(s[0] == before[o][1][0] and float(s[4]) > 800, "%s: the own car waits: %s" % (o.name, s))
    for o in people:
        k = kinds(o)
        check(k.count(603) == 3 and k.count(562) == (o is p) and k.count(475) == (o is q), "%s: three of the race's car, nobody's own but the own one: %s" % (o.name, sorted(k)))
    waitFor(lambda: all(o.phase() == "racing" for o in people), 8)
    time.sleep(1)
    # a wreck, with its driver
    p.lua("local t = require('track').point(require('race').track, 1) vehicle.setPosition(player.vehicle(), t.x, t.y, t.z + 1)")  # (away from the others)
    time.sleep(1.5)
    p.lua("local x, y, z = player.position() for _ = 1, 4 do world.explosion(x, y, z, 2) wait(200) end player.setHealth(0)")
    q.press("Y")
    q.g.send("press Y 1300")
    time.sleep(3)
    check(models((q,)) == ["603"], "held Yes: the same car")
    check(waitFor(lambda: p.lua("return player.isPlaying() and player.health() > 0 and player.vehicle() ~= nil") == "true", 60) and p.phase() == "racing", "after a wreck and the hospital: on with the race")
    time.sleep(3)
    check(models((p,)) == ["603"] and waitFor(lambda: kinds(p).count(603) == 1 + int(p.lua("local n = 0 for i = 2, 3 do n = n + (multiplayer.vehicle(i) and 1 or 0) end return n")), 10), "in the same car again, the wreck is gone: %s" % sorted(kinds(p)))
    p.picture("own_after_wreck")
    # the third leaves in the middle
    r.lua("require('race').give_up()")
    time.sleep(1)
    r.press("N")
    r.picture("own_way_back")
    check(home(r) and far(r.lua(PLACE).split(), before[r][0]) < 2.5 and r.lua("return player.vehicle()") in ("nil", ""), "the third leaves: on foot where they were (%s)" % r.lua(PLACE))
    for o in (p, q):
        finish(o)
    check(waitFor(lambda: p.lua("return require('race').over ~= nil") == q.lua("return require('race').over ~= nil") == "true", 60), "over")
    together(*[lambda o=o: o.press("N") for o in (p, q)])

    def back(o, what):
        check(home(o), "%s: %s is back" % (what, o.name))
        if o is p and "bike" not in what:  # (the hospital has cleared his away: it is one like it)
            p.lua("OWN = player.vehicle()")
            check(p.lua(LOOK) == tuned, "with all that was done to it: " + p.lua(LOOK))
        time.sleep(2)
        place, car = o.lua(PLACE).split(), o.lua(STATE).split()
        check(far(place, before[o][0]) < 2.5, "%s: %s at the old place: %s" % (what, o.name, place))
        check(car[0] == before[o][1][0] and far(car[2:], before[o][1][2:]) < 2.5 and abs(float(car[1]) - float(before[o][1][1])) < 30, "%s: the same car where it was, as it was: %s" % (what, car))
        check((o.lua("return player.vehicle() == OWN") == "true") == (o is p), "%s: %s" % (what, "in it" if o is p else "beside it"))
        k = kinds(o)
        check(k.count(603) + k.count(468) == 0 and k.count(int(car[0] if car[0].isdigit() else 0)) == 1, "%s: nothing is left of the race, nothing is there twice: %s" % (what, sorted(k)))
        check(o.lua("return player.isPlaying()") == "true", "can play")
    for o in (p, q):
        back(o, "after the race")
    three(lambda o: o.picture("own_after"))
    here = at(p)
    p.g.send("key W down")
    time.sleep(2)
    p.g.send("key W up")
    check(far(here, at(p)) > 3, "and it drives: %.1f m" % far(here, at(p)))
    # the mountain, by bike; the guest leaves the game in the middle
    time.sleep(2)
    p.lua("vehicle.setPosition(OWN, %s, %s, %s) vehicle.setHeading(OWN, 30)" % tuple(before[p][1][2:]))
    r.lua("player.teleport(%s + 3, %s, %s)" % tuple(before[p][1][2:]))  # the third gets in beside the host, and does not race
    time.sleep(3)
    print("    the third rides along:", r.g.send("net ride 0"))
    rides = waitFor(lambda: " me=ride" in r.g.send("net"), 12)
    p.press("R", "Down", "Enter", "Down", "Enter", "Down", "Enter")
    check(q.until("asked", 5), "asked")
    three(lambda o: o.picture("own_mountain"))
    r.press("N")
    q.press("Y")
    check(waitFor(lambda: p.phase() == q.phase() == "racing", 60), "down the mountain")
    check(models((p, q)) == ["468"] * 2, "by bike")
    if check(rides, "the third was in the host's car"):
        h = r.lua("local x, y, z = player.position() return player.vehicle() or 0, player.health(), z - world.groundZ(x, y, z + 1), x, y").split()
        check(h[0] == "0" and int(h[1]) > 90 and abs(float(h[2])) < 3 and far(h[3:], before[p][0]) < 12, "which has gone: they stand where it was: %s" % h)
        r.picture("own_passenger")
    time.sleep(2)
    together(lambda: p.picture("own_bikes"), lambda: q.picture("own_bikes"))
    where = [float(v) for v in before[q][0]]
    q.g.send("net leave")
    time.sleep(2)
    check(q.phase() == "racing", "the guest's connection ends: on alone")
    q.lua("require('race').leave()")
    check(waitFor(lambda: not there(q), 40) and far(at(q), where) < 2.5, "then back at the own place, and the races are gone: %s" % (at(q),))
    time.sleep(1)
    check(kinds(q).count(475) == 1 and not kinds(q).count(468), "with the own car: %s" % sorted(kinds(q)))
    q.picture("own_alone")
    p.lua("require('race').leave()")
    back(p, "the bike race left")


def raceAll(people, maker=0):
    for o in people:
        home(o)
    people[maker].press("R", "Down", "Enter", "Enter", "Enter")
    for i, o in enumerate(people):
        if i != maker:
            check(o.until("asked", 8), "%s is asked" % o.name)
            o.press("Y")
    return check(waitFor(lambda: all(o.phase() == "racing" for o in people), 60), "all race: " + " ".join(o.phase() for o in people))


HOP = ("SLIDING = true; thread(function() local r, t = require('race'), require('track'); while SLIDING do local n = (r.people[multiplayer.id() or 1] or {}).passed; "
       "local p = r.phase == 'racing' and n and t.point(r.track, n + 1); local c = player.vehicle(); if p and c then vehicle.setPosition(c, p.x, p.y, p.z + 1.2) end wait(1300) end end)")


def finish(o, seconds=200):
    o.lua(HOP)  # from checkpoint to checkpoint: the way between them is tried elsewhere
    ok = o.until("finished", seconds)
    o.lua("SLIDING = false")
    return check(ok, "%s finishes" % o.name)


SLOW = ("SLIDING = true; thread(function() local r, t = require('race'), require('track'); while SLIDING do local n = (r.people[multiplayer.id() or 1] or {}).passed; "
        "local p = r.phase == 'racing' and n and t.point(r.track, n + 1); local c = player.vehicle(); if p and c then local x, y, z = vehicle.position(c); "
        "local d = math.max(0.01, t.flat({x=x,y=y}, p)); if d > 30 then local s = 0.8 / d; vehicle.setPosition(c, x + (p.x-x)*s, y + (p.y-y)*s, z + (p.z+1.2-z)*s) end end wait(100) end end)")


BEHIND = ("local p = multiplayer.player(2) local c, h = player.vehicle(), math.rad(p.heading) vehicle.setPosition(c, p.x + math.sin(h) * 9, p.y - math.cos(h) * 9, p.z + 0.3) "
          "vehicle.setHeading(c, p.heading) vehicle.repair(c) vehicle.setHealth(c, 1000)")


def shootAt(o, at, number):
    """What three seconds of bullets from `o`, put beside `at`, cost: the car and the person together."""
    health = "return vehicle.health(player.vehicle()) + player.health()"
    o.lua("local p = multiplayer.player(%d) local h = math.rad(p.heading) local c = player.vehicle() "
          "vehicle.setPosition(c, p.x - math.cos(h) * 7, p.y - math.sin(h) * 7, p.z + 0.3) vehicle.setHeading(c, p.heading)" % (2 - number))
    time.sleep(2.5)
    o.g.send("trainer weapon %d 9000" % UZI)
    time.sleep(1)
    x, y, z = [float(v) for v in at.lua("return vehicle.position(player.vehicle())").split()]
    gun = Shooter(o.g, number)
    gun.start("shots_%s_%d" % (o.name, int(time.time())))
    before = float(at.lua(health))
    good = gun.onto((x, y, z))
    gun.hold(3.0)
    o.picture("shooting")
    rows = gun.stop()
    cost = before - float(at.lua(health))
    n = len([1 for k in rows if "shot%d" % number in k])
    print("    %s shoots at %s: on it %s, %d rows with bullets, cost %.0f" % (o.name, at.name, good, n, cost))
    return cost if good and n else None


def ghosts(*people):
    """Two or more: the first home is a ghost, watches, switches, drives through the others; then each way out."""
    a, rest = people[0], people[1:]
    a.g.send("net host " + LINE)
    for o in rest:
        o.g.send("net join " + LINE)
    check(waitFor(lambda: all(o.lua("local n = 0 for _ in pairs(require('race').has) do n = n + 1 end return n") == str(len(people) - 1) for o in people), 60), "connected")
    a.g.send("net rules 2")
    time.sleep(8)
    for o in people:
        streets(o, False, "before")
    if len(people) == 2:  # one who does not race but stands there keeps their traffic
        b = rest[0]
        a.press("R", "Down", "Enter", "Enter", "Enter")
        b.until("asked", 8)
        b.press("N")
        check(a.until("racing", 60), "the host races, the guest does not")
        x, y, z = at(a)
        b.lua("player.teleport(%f, %f, %f)" % (x + 12, y + 6, z + 0.5))
        time.sleep(12)
        streets(a, True, "a guest beside the race")
        streets(b, False, "a guest beside the race")
        together(*[lambda o=o: o.picture("beside") for o in people])
        a.lua("require('race').leave()")
        time.sleep(10)
        streets(a, False, "left the race")
    raceAll(people)
    time.sleep(1)
    for o in people:
        streets(o, True, "the race")
    if len(people) == 2:
        check((shootAt(a, rest[0], 0) or 0) > 20, "two who race do hurt each other")
        rest[0].lua("vehicle.repair(player.vehicle()) vehicle.setHealth(player.vehicle(), 1000) player.setHealth(100)")
    for o in rest:
        o.lua(SLOW)
    finish(a)
    time.sleep(0.7)
    w = watchOf(a)
    check(w[0] == 0 and w[2] == 1, "home: a ghost at once, still in the own car: %s" % w)
    a.picture("ghost_results")
    time.sleep(1)
    for o in rest:
        now = inWorld(o)
        check(o.lua("return multiplayer.vehicle(1) or 0") == "0" and now[0] <= len(rest) and now[2] <= len(rest), "home: gone for %s: %d cars, %d people" % (o.name, now[0], now[2]))
    paid = a.lua(PAID)
    check(waitFor(lambda: (watchOf(a) or [0])[0] == 1, 8), "after three seconds: watching")
    time.sleep(3)
    w = watchOf(a)
    check(w[1] >= 1 and w[3] == 0 and w[4] in (0, -1), "the own car and person: not drawn, touch nothing: %s" % w)
    together(*[lambda o=o: o.picture("watching") for o in people])
    still = "local v = player.vehicle() return v and vehicle.speed(v) or 0, player.health(), player.wanted()"
    for _ in range(4):
        print("    the watcher:", a.lua(still), a.lua("local x, y, z = player.position() return x, y, z"), a.lua(GHOST))
        time.sleep(1)
    for o in rest:
        check(" w0=3" in o.g.send("net") and o.lua("return multiplayer.vehicle(1) or 0") == "0", "%s has no car of the watcher" % o.name)
    # who is next: mouse, controller, finger
    seen = [a.lua(GHOST)]
    a.g.send("press MouseLeft 150")
    time.sleep(1)
    seen.append(a.lua(GHOST))
    a.picture("watch_mouse")
    c = Controller(a.g)
    time.sleep(0.5)
    c.press(CROSS)
    time.sleep(1)
    seen.append(a.lua(GHOST))
    a.picture("watch_pad")
    c.press(TRIANGLE)
    check(waitFor(lambda: watchOf(a)[0] == 0, 10), "Triangle: back in the own car")
    time.sleep(1)
    check(a.lua("return player.vehicle() ~= nil") == "true", "and still inside it")
    a.picture("ghost_drives_pad")
    time.sleep(2)
    check(a.lua(PAID) == paid, "no pay for a flight: $%s, $%s before" % (a.lua(PAID), paid))
    a.lua(BEHIND)
    time.sleep(2)
    check(a.lua("return multiplayer.vehicle(2) or 0") != "0", "the ghost sees the racer")
    for o in rest:
        check(o.lua("return multiplayer.vehicle(1) or 0") == "0" and " w0=1" in o.g.send("net"), "%s does not see the ghost that drives along" % o.name)
        streets(o, True, "a ghost drives along")
    streets(a, True, "a ghost drives along")
    together(*[lambda o=o: o.picture("along") for o in people])
    c.press(TRIANGLE)
    check(waitFor(lambda: watchOf(a)[0] == 1, 10), "Triangle: watching again")
    paid = a.lua(PAID)  # (being put behind the racer may count as a jump)
    time.sleep(2)
    c.press(TRIANGLE)
    waitFor(lambda: watchOf(a)[0] == 0, 10)
    time.sleep(3)
    check(a.lua(PAID) == paid, "no pay for a flight: $%s" % a.lua(PAID))
    c.press(TRIANGLE)
    a.g.send("pad2 off")
    a.g.send("touch on")
    a.g.send("glyphs sim touch")
    time.sleep(1.5)
    before = a.lua(GHOST)
    a.g.send("touch down 1 0.5 0.4")
    time.sleep(0.1)
    a.g.send("touch up 1 0.5 0.4")
    time.sleep(1)
    seen += [before, a.lua(GHOST)]
    a.picture("watch_touch")
    button = a.g.send("lua button after watch")
    check(button.startswith("ok"), "the button Drive as spectator: " + button)
    a.g.send("touch down 1 " + button[3:])
    time.sleep(0.1)
    a.g.send("touch up 1 " + button[3:])
    check(waitFor(lambda: watchOf(a)[0] == 0, 10), "by finger back in the own car")
    a.g.send("touch off")
    a.g.send("glyphs sim off")
    print("    watched:", seen)
    if len(people) > 2:
        check(seen[0] != seen[1] != seen[2] and seen[3] != seen[4], "click, Cross and a tap each show the next one")
    else:
        check(set(seen) == {"2"}, "two players: the other one")
    # through a racer, shots
    b = rest[0]
    b.lua("SLIDING = false")
    time.sleep(1.5)
    if len(people) == 2:
        check(shootAt(a, b, 0) == 0, "the ghost's bullets do nothing to the racer")
        check(shootAt(b, a, 1) == 0, "the racer's bullets do nothing to the ghost")
    for side in (0, 1):  # the ghost goes through the racer's car; both games look at the racer
        was = b.lua("local v = player.vehicle() return vehicle.health(v), player.health(), vehicle.position(v)").split()
        a.lua("thread(function() local c = player.vehicle() local p = multiplayer.player(2) for i = -20, 20 do vehicle.setPosition(c, p.x + i * %s, p.y + i * %s, p.z + 0.3) wait(60) if i == 0 then wait(700) end end "
              "vehicle.repair(c) vehicle.setHealth(c, 1000) end)"
              % (("0.3", "0") if side == 0 else ("0", "0.3")))
        time.sleep(1.9)
        together(lambda: a.picture("through_%d" % side), lambda: b.picture("through_%d" % side))
        time.sleep(3)
        now = b.lua("local v = player.vehicle() return vehicle.health(v), player.health(), vehicle.position(v)").split()
        moved = sum(abs(float(p) - float(q)) for p, q in zip(was[2:4], now[2:4]))
        check(was[:2] == now[:2] and moved < 0.5, "through the racer: health %s -> %s, moved %.2f m" % (was[:2], now[:2], moved))
    a.lua(BEHIND)
    time.sleep(1.5)
    a.lua(BEHIND)  # (out of the house the last way through ended in)
    time.sleep(1.5)
    a.press("F")
    check(waitFor(lambda: watchOf(a)[0] == 1, 10), "F: watching")
    # out 1: the race is over for all
    together(*[lambda o=o: finish(o) for o in rest])
    check(waitFor(lambda: all(o.lua("return require('race').over ~= nil") == "true" for o in people), 15), "over for all")
    for _ in range(12):
        print("    back:", a.g.send("net").split(" watch=")[1].split(" w1=")[0], ["%.1f" % v for v in at(a)])
        time.sleep(0.3)
    together(*[lambda o=o: o.picture("over") for o in people])
    a.lua("HERE = {vehicle.position(player.vehicle())}")
    a.lua("local p = multiplayer.player(2) local c, h = player.vehicle(), math.rad(p.heading) if c then vehicle.setPosition(c, p.x - math.sin(h) * 14, p.y + math.cos(h) * 14, p.z + 3.5) vehicle.freeze(c, true) end")
    b.lua("game.native('SET_CAMERA_BEHIND_PLAYER')")  # the host's name behind the guest's list
    check(waitFor(lambda: all(o.lua("return multiplayer.vehicle(%d) or 0" % (2 if o is a else 1)) != "0" for o in (a, b)), 10), "over: they see one another again")
    time.sleep(1.5)
    together(*[lambda o=o: o.picture("over_names") for o in people])
    check(a.lua("return player.vehicle() ~= nil") == "true", "in the own car")
    a.lua("vehicle.setPosition(player.vehicle(), HERE[1], HERE[2], HERE[3] + 0.3) vehicle.freeze(player.vehicle(), false)")
    time.sleep(1)
    for o in people:
        streets(o, False, "over", 40)
        whole(o, "the race is over")
        o.press("N")
        check(o.phase() == "free", "N closes the list")

    def again(what, out, who=a, last=False):
        if not last:
            for o in people:
                waitFor(lambda: o.lua("return require('stage').busy() == nil") == "true", 60)
        raceAll(people)
        finish(a)
        check(waitFor(lambda: (watchOf(a) or [0])[0] == 1, 12), what + ": watching before")
        time.sleep(1.5)
        out()
        whole(who, what)

    def backToFree():
        for o in people:
            if o.phase() == "racing":
                o.lua("require('race').give_up()")
        waitFor(lambda: all(o.phase() in ("finished", "free") for o in people), 10)
        time.sleep(1)
        for o in people:
            o.lua("require('race').leave()")
        time.sleep(1)
    again("gives up the watching (leaves the race)", lambda: a.lua("require('race').leave()"))
    backToFree()
    again("the racer gives up", lambda: [o.lua("require('race').give_up()") for o in rest])
    backToFree()
    # (a mission cannot begin while connected: sa_net.cpp lockMissions)
    raceAll(people)  # death while watching: the hospital, then whole
    finish(a)
    waitFor(lambda: (watchOf(a) or [0])[0] == 1, 12)
    time.sleep(1)
    a.lua("player.setHealth(0)")
    check(waitFor(lambda: (watchOf(a) or [1])[0] == 0, 5), "death: nothing is held")
    a.picture("death")
    for o in rest:
        o.lua("require('race').give_up()")
    check(waitFor(lambda: a.lua("return player.isPlaying() and player.health() > 0") == "true", 60), "out of the hospital")
    whole(a, "death", 20)
    backToFree()
    if os.path.isdir(os.path.join(a.g.data, "mods", NAME)):  # (the built-in script cannot be loaded again)
        again("the mod is loaded again", lambda: print("   ", a.g.send("lua reload %s" % NAME)))
        backToFree()
        for o in people:
            o.lua("require('race').hello()")
    for o in people:
        check(waitFor(lambda: there(o) and o.lua("local n = 0 for _ in pairs(require('race').has) do n = n + 1 end return n") == str(len(people) - 1), 15), "%s: the races are there" % o.name)
    # the racer's game leaves, then the watcher's own
    if len(people) > 2:
        raceAll(people)
        finish(a)
        check(waitFor(lambda: (watchOf(a) or [0])[0] == 1, 12), "watching")
        gone = int(a.lua(GHOST))
        people[gone - 1].g.send("net leave")
        check(waitFor(lambda: a.lua(GHOST) not in (str(gone), "0", "-1"), 15), "the one watched leaves the game: on to %s" % a.lua(GHOST))
        people[gone - 1].lua("require('race').leave()")
        a.g.send("net leave")
    else:
        raceAll(people)
        finish(b)
        check(waitFor(lambda: (watchOf(b) or [0])[0] == 1, 12), "the guest watches the host")
        time.sleep(1)
        a.g.close()
        a.dead = True
        b.picture("host_gone")
        check(waitFor(lambda: (watchOf(b) or [0])[0] == 0, 90), "the host's game is gone")
        whole(b, "the host's game is gone", 90)
        streets(b, False, "the connection is lost", 40)
        return
    whole(a, "the watcher leaves the game")


def main():
    what = sys.argv.pop(1) if len(sys.argv) > 1 and sys.argv[1] in ("alone", "tracks", "save", "two", "keys", "phone", "ghosts", "ghosts4", "words", "own") else "alone"
    ap = gamectl.hidden_parser(__doc__, 47830, keep=True, save="outside")
    ap.add_argument("--shots", help="a folder for pictures")
    ap.add_argument("--free", action="store_true", help="phone, keys: both games started into free roam as the launcher does, and a race in San Fierro")
    ap.add_argument("--track", type=int, help="tracks: only this one")
    ap.add_argument("--mod", action="store_true", help="the example folder as a mod, not the races in the game")
    ap.add_argument("--line", default=LINE, help="address and port of the games' connection")
    a = ap.parse_args()
    globals()["LINE"] = a.line
    mods = [MOD] if a.mod or what == "save" else None
    both = {"SA_NET_FREEROAM": "1", "SA_NET_WAIT": "1", "SA_NET_CODE": CODE}
    start = [dict(both, SA_NET_HOST=str(PORT), SA_NET_PLAYERS="2"), dict(both, SA_NET_JOIN="127.0.0.1:%d" % PORT)] if a.free else [{}] * 4
    games = [gamectl.HiddenGame(a.exe, a.iso, a.data, a.port + i, keep=a.keep, prefix="race_%d_" % i, save=None if a.free else a.save, mods=mods, env=dict(start[i], **({"SA_MODS": "0"} if i else {}))) for i in range(4 if what == "ghosts4" else 3 if what == "own" else 2 if what in ("two", "keys", "phone", "ghosts", "words") else 1)]
    try:
        if a.free:
            together(*[g.wait for g in games])
            check(all([in_world(g, 120) for g in games]), "both in the world, without a save or a key")
        else:
            together(*[g.boot for g in games])
        for g in games:
            g.run("trainer weather 1", "trainer time 12 0")
        people = [Player(g, n, a.shots) for g, n in zip(games, ("host", "guest", "third", "fourth"))]
        for p in people:
            p.only, p.free = a.track, a.free
        {"alone": alone, "tracks": tracks, "save": save, "two": two, "keys": byKeys, "phone": byPhone, "words": words, "ghosts": ghosts, "ghosts4": ghosts, "own": own}[what](*people)
        for p in people:
            if not getattr(p, "dead", False):
                p.clean()
    finally:
        for g in games:
            g.close()
    print("%d failed" % len(check.fails))
    return 1 if check.fails else 0


if __name__ == "__main__":
    sys.exit(main())
