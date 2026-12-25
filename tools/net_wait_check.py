#!/usr/bin/env python3
"""Multiplayer started from outside, and a host that crashes, with two real hidden games (docs/MULTIPLAYER.md): SA_NET_WAIT for the
host and the guest, a taken port, a list of addresses, the invite, other mods, a skin while the trainer is off for everybody, the host's
process killed and started again.

    python3 tools/net_wait_check.py --exe build/sa --iso GAME.iso --data EMPTY_FOLDER [--shots FOLDER]
    ... --new-game       two new games instead: the host waits for the end of its first mission, the guest leaves its own once it is in
    ... --free-roam      the launcher's other ways: free roam with free roam, free roam with a story save (both ways round), a host in free
                         roam that crashes, "Whole map open" for who has the story; and a start without multiplayer, which nothing may change

Exits non-zero when a check fails.
"""
import os
import re
import shutil
import socket
import struct
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402
from mission_start_check import guest_bytes  # noqa: E402
from net_play_check import field, page, together, waitFor  # noqa: E402

ON_MISSION_OFFSET, SCRIPT_SPACE = 0x66B510, 0x6B1FF0  # kOnMissionOfsVar, kScriptSpace: src/game/sa_addr.h
TAKEN, CODE, MOD = 7795, "ABCD2345", "multiplayer-tag"


def log(g):
    with open(g.log_path, errors="replace") as f:
        return f.read()


def net(g):
    return g.send("net")


def on_mission(g, value=None):
    """the game's "a mission is running" variable; `value`: writes it"""
    at = SCRIPT_SPACE + struct.unpack("<I", guest_bytes(g, ON_MISSION_OFFSET, 4))[0]
    if value is not None:
        g.send("poke 0x%x %s" % (at, struct.pack("<I", value).hex()))
    return struct.unpack("<I", guest_bytes(g, at, 4))[0]


def new_game(a, check):
    """two people who have never played: both start a new game; the host dies in the first mission, the guest's ends when it is let in"""
    wait = {"SA_NET_WAIT": "1", "SA_NET_CODE": CODE}
    games = {"host": gamectl.HiddenGame(a.exe, a.iso, a.data, a.port, keep=a.keep, prefix="net_wait_new0_", env=dict(wait, SA_NET_HOST=str(TAKEN))),
             "guest": gamectl.HiddenGame(a.exe, a.iso, a.data, a.port + 1, keep=a.keep, prefix="net_wait_new1_", env=dict(wait, SA_NET_JOIN="127.0.0.1:%d" % TAKEN))}

    def begin(name, g):
        g.wait()
        started = []
        for _ in range(150):  # the intro, then the first mission
            g.send("press Shift 150")
            time.sleep(2)
            started.append(not net(g).startswith("ok off"))
            if "Finish your mission" in log(g) or any(started):
                break
        if name == "host":
            check(not any(started), "host, a new game: nothing starts during the intro")
            check("Finish your mission" in log(g), "host: in the first mission the player reads what it waits for")
        else:
            check(waitFor(lambda: not net(g).startswith("ok off"), 120), "guest: it asks for the host's game from the first mission")

    try:
        together(*[lambda name=name, g=g: begin(name, g) for name, g in games.items()])
        time.sleep(5)
        check(net(games["host"]).startswith("ok off") and on_mission(games["host"]), "the host's does not start while it runs")
        check("the own mission ends" not in log(games["guest"]) and on_mission(games["guest"]), "the guest's mission goes on while nobody has let it in")
        if a.shots:
            games["host"].send("screenshot %s" % os.path.join(a.shots, "new_game.png"))
        games["host"].send("native 0223 1 0")  # dead: the mission has failed
        check(waitFor(lambda: net(games["host"]).startswith("ok hosting"), 40), "the host's game opens by itself")
        check(waitFor(lambda: net(games["guest"]).startswith("ok joined"), 40), "and the guest is in")
        check(waitFor(lambda: "the own mission ends" in log(games["guest"]), 20), "the guest's own mission ends then")
        games["guest"].send("native 0223 1 0")  # to the hospital, where the host is
        time.sleep(4)
        if a.shots:
            games["guest"].send("screenshot %s" % os.path.join(a.shots, "new_game_together.png"))
        check(waitFor(lambda: " p1=foot" in net(games["host"]) and " p0=foot" in net(games["guest"]), 30), "both wake up at the hospital and see each other")
    finally:
        for g in games.values():
            g.close()


def free_roam(a, check):
    names = {"host": {"SA_NET_HOST": "7777", "SA_NET_PLAYERS": "2"}, "guest": {"SA_NET_JOIN": "127.0.0.1:7777"}}

    def game(who, free):  # what the launcher sets (launcher/model/netplay.cpp)
        env = dict(names[who], SA_NET_WAIT="1", SA_NET_CODE=CODE, **({"SA_NET_FREEROAM": "1"} if free else {}))
        return gamectl.HiddenGame(a.exe, a.iso, a.data, a.port + (who == "guest"), keep=a.keep, prefix="net_free_%s_" % who, save=a.save, log_mode="a", env=env)

    def up(g, free):
        g.wait()
        if not free:
            waitFor(lambda: "Multiplayer starts by itself" in log(g), 20, 0.1)
            g.load_save()

    def both(h, g, seconds=40):
        return waitFor(lambda: net(h).startswith("ok hosting") and net(g).startswith("ok joined") and " p0=" in net(g) and " p1=" in net(h), seconds)

    def stars(g):
        return int(gamectl.reply_fields(g.send("trainer status"), 1).get("wanted") or 0)

    for host_free, guest_free in ((True, True), (True, False), (False, True)):
        title = "%s hosts, %s joins" % tuple("free roam" if f else "a story save" for f in (host_free, guest_free))
        host, guest = game("host", host_free), game("guest", guest_free)
        try:
            together(lambda: up(host, host_free), lambda: up(guest, guest_free))
            check(both(host, guest), title + ": together, nobody has pressed anything")
            for g, free in ((host, host_free), (guest, guest_free)):
                check((" locked=0" if free else " locked=1") in net(g), "  %s: %s" % ("free roam" if free else "story save", "side jobs and save houses are free" if free else "missions wait"))
                check(os.path.isdir(os.path.join(g.data, "mc0_freeroam")) == free, "  its saves: %s" % ("mc0_freeroam" if free else "mc0, and no other folder"))
            story = next((g for g, free in ((host, host_free), (guest, guest_free)) if not free), None)
            if story:
                check(waitFor(lambda: "open=1" in story.send("net map") and story.send("net map").count("gone,taken") == 2, 15), "  the story save: the whole map is open, no roadblocks")
                story.send("trainer neverwanted 0")
                story.send("trainer tp -1990 140 28 0")
                time.sleep(12)
                state = story.send("net map")
                check("stat=0" in state and "closed=1" in state and stars(story) == 0, "  in San Fierro, which its story has not opened: no police")
                host.send("net leave")
                check(waitFor(lambda: net(guest).startswith("ok off"), 12), "  the host ends it")
                story.send("trainer tp 2027 -1420 17 0")
                check(waitFor(lambda: story.send("net map").count("there,own") == 2, 25), "  home again: the roadblocks of the story stand as before")
            else:
                host.proc.kill()
                host.proc.wait()
                host.log.close()
                check(waitFor(lambda: net(guest).startswith("ok looking"), 20), "  the host's game is killed: the guest looks for it")
                host.start()
                host.wait()
                check(both(host, guest, 60), "  started again: together again, nobody has pressed anything")
        finally:
            for g in (host, guest):
                g.close()

    # ---- and Play, as ever ----
    for k in [k for k in os.environ if k.startswith("SA_NET_")]:
        del os.environ[k]
    g = gamectl.HiddenGame(a.exe, a.iso, a.data, a.port, keep=a.keep, prefix="net_free_none_", save=a.save)
    try:
        g.wait()
        check(g.load_save(), "Play without any of it: the save is loaded")
        time.sleep(5)
        text = log(g)
        check(net(g).startswith("ok off") and "error" in g.send("freeroam") and not re.search(r"\[freeroam\]|\[net\]|[Mm]ultiplayer", text), "  no session, no free roam, not a word about it")
        check(not os.path.exists(os.path.join(g.data, "mc0_freeroam")), "  no new folder for saves")
        state = g.send("net map")
        check("open=0" in state and state.count("there,own") == 2, "  the map is as the story has it")
    finally:
        g.close()


def main():
    ap = gamectl.hidden_parser(__doc__, 47830, keep=True, save="outside")
    ap.add_argument("--shots", help="a folder for pictures")
    ap.add_argument("--new-game", action="store_true")
    ap.add_argument("--free-roam", action="store_true")
    a = ap.parse_args()
    check = gamectl.Checks()
    if a.shots:
        a.shots = os.path.abspath(a.shots)
        os.makedirs(a.shots, exist_ok=True)
    if a.new_game or a.free_roam:
        (new_game if a.new_game else free_roam)(a, check)
        print("%d failed" % len(check.fails))
        return 1 if check.fails else 0

    busy = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)  # somebody else has the port the host asks for
    busy.bind(("0.0.0.0", TAKEN))
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    mods = tempfile.mkdtemp(prefix="net_wait_mods_")
    shutil.copytree(os.path.join(root, "examples", "mods", MOD), os.path.join(mods, MOD))
    wait = {"SA_NET_WAIT": "1", "SA_NET_CODE": CODE}
    host = gamectl.HiddenGame(a.exe, a.iso, a.data, a.port, keep=a.keep, prefix="net_wait_host_", save=a.save, log_mode="a",
                              env=dict(wait, SA_NET_HOST=str(TAKEN), SA_NET_PLAYERS="2"))
    guest = gamectl.HiddenGame(a.exe, a.iso, a.data, a.port + 1, keep=a.keep, prefix="net_wait_guest_", save=a.save,
                               env=dict(wait, SA_NET_JOIN="127.0.0.1:7999,127.0.0.1:%d" % (TAKEN + 1), SA_MODS_DIR=mods))

    def picture(name, g):
        if a.shots:
            g.send("screenshot %s" % os.path.join(a.shots, name + ".png"))

    def start(g, name):
        g.wait()
        check(waitFor(lambda: "Multiplayer starts by itself" in log(g), 20, 0.1), "%s: a notice says what it waits for" % name)
        check(net(g).startswith("ok off"), "%s: nothing has started yet" % name)
        picture("1_load_" + name, g)
        check(g.load_save(), "%s: the save is loaded" % name)

    try:
        together(lambda: start(host, "host"), lambda: start(guest, "guest"))
        check(waitFor(lambda: net(host).startswith("ok hosting"), 20), "the host's game opens by itself")
        check("its address is another one now" in log(host), "the port was taken: the host reads that the address has changed")
        check(waitFor(lambda: "joined id=1" in net(guest), 30), "the guest is in, at the second address of its list")
        picture("2_together", guest)
        check(waitFor(lambda: "other mods: scripts or data" in log(host) and "other mods: scripts or data" in log(guest), 10), "both read that their mods differ")

        # ---- the page: the invite ----
        host.send("mppage open")
        time.sleep(1)
        check(page(host, "Copy invite"), "the host's page has Copy invite")
        invite = host.send("mppage clip")[3:]
        check(":%d" % (TAKEN + 1) in invite and "Code: " + CODE in invite and "version" in invite, "the invite has the port the game really has: %s" % re.sub(r"\d+\.\d+\.\d+\.\d+", "A.B.C.D", invite))
        picture("3_page_host", host)
        host.send("mppage close")
        guest.send("net leave")
        time.sleep(8)
        check(net(guest).startswith("ok off"), "who leaves stays out")
        guest.send("mppage open")
        time.sleep(1)
        picture("4_page_guest", guest)
        guest.send("mppage clip see you at nine")
        page(guest, "Paste invite")
        check("You have not copied an invite" in guest.send("mppage state"), "no invite in the clipboard: the page says so")
        guest.send("mppage clip " + re.sub(r"version [^)]*", "version 0.0.9", invite))
        page(guest, "Paste invite")
        check("The host has version 0.0.9" in guest.send("mppage state"), "an invite of another version: the page says so")
        guest.send("mppage clip " + invite)
        page(guest, "Paste invite")
        check(waitFor(lambda: "joined id=1" in net(guest), 30), "the pasted invite joins")
        picture("5_page_in", guest)
        guest.send("mppage close")

        # ---- looks stay free when the trainer is not ----
        host.send("net rules 1")
        check(waitFor(lambda: field(guest, "rules") == "1"), "the host switches the trainer off")
        check("error" in guest.send("trainer weapon 31 100"), "a weapon from the trainer: refused")
        check(guest.send("trainer skin 105").startswith("ok"), "a skin from the trainer: allowed")
        check(waitFor(lambda: struct.unpack("<H", guest_bytes(guest, int(re.search(r"ped=([0-9a-f]+)", guest.send("trainer status")).group(1), 16) + 0x22, 2))[0] == 105, 10), "and worn")

        # ---- the host's game crashes ----
        host.proc.kill()
        host.proc.wait()
        host.log.close()
        check(waitFor(lambda: net(guest).startswith("ok looking"), 20), "the host's game is killed: the guest looks for it")
        time.sleep(2)
        row = net(guest)
        check(" locked=0" in row and " p0=" not in row and " rules=0" in row, "nobody is left in the streets, missions and trainer are free")
        check("Connection lost, looking for the host" in log(guest), "and the player reads it")
        picture("6_lost", guest)
        check(guest.send("trainer status").startswith("ok ped="), "the guest goes on playing")
        host.start()
        start(host, "host again")
        check(waitFor(lambda: net(host).startswith("ok hosting"), 20), "the host's game opens again")
        check(waitFor(lambda: "joined id=1" in net(guest) and " p0=" in net(guest) and " p1=" in net(host), 30), "and the guest is back by itself")
        host.send("net leave")
        check(waitFor(lambda: net(guest).startswith("ok off"), 10), "the host ends it on purpose: the guest does not look")
        time.sleep(8)
        check(net(guest).startswith("ok off") and net(host).startswith("ok off"), "and nothing starts again")
    finally:
        for g in (host, guest):
            g.close()
        shutil.rmtree(mods, ignore_errors=True)
        busy.close()
    print("%d failed" % len(check.fails))
    return 1 if check.fails else 0


if __name__ == "__main__":
    sys.exit(main())
