#!/usr/bin/env python3
"""The Open map mod in hidden games: alone, in a mission, over a save and a load, and with a guest.

    python3 tools/openmap_live.py --save SAVE [--exe build/sa] [--iso DISC]

SAVE: a story save that has opened nothing yet (`net map` says stat=0), as tools/net_wait_check.py --free-roam wants it. The switch
is the mod's own setting, through a mods folder made for the run. Exit code 0 = pass."""
import os
import shutil
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402
from net_hard_check import roadblocks  # noqa: E402
from net_play_check import together, waitFor  # noqa: E402
from net_wait_check import net, on_mission  # noqa: E402
from save_keep_check import save_into_slot_2  # noqa: E402

PORT, CODE = 7796, "ABCD2345"
HOME, SAN_FIERRO, VENTURAS = "2027 -1420 17 0", "-1990 140 28 0", "2030 1545 11 0"


def state(g):
    return g.send("net map")


def stars(g):
    return int(gamectl.reply_fields(g.send("trainer status"), 1).get("wanted") or 0)


def gone(g):
    return state(g).count("gone,taken") == 2


def there(g):
    return state(g).count("there,own") == 2


def closed_part(g, place, seconds=12):
    """stands in a closed part for a while -> the stars; -1: the game does not call it closed"""
    g.send("trainer tp " + place)
    time.sleep(seconds)
    return stars(g) if "closed=1" in state(g) else -1


def go_home(g):
    g.send("trainer tp " + HOME)
    g.send("native 0110 0")  # CLEAR_WANTED_LEVEL


def played_alone(g, check):
    check("stat=0" in state(g), "the save has opened nothing yet (%s)" % state(g))
    check("on=0" in g.send("openmap") and "installed=1" in g.send("openmap"), "the game has put the folder there, switched off (%s)" % g.send("openmap"))
    check(there(g) and "open=0" in state(g), "off: the roadblocks stand")
    check(closed_part(g, SAN_FIERRO) == 4, "off: four stars in San Fierro, so the check can fail")
    go_home(g)
    g.send("openmap force on")
    check(waitFor(lambda: "open=1" in state(g) and gone(g), 10), "on: open, both groups of roadblocks are gone")
    for name, place in (("San Fierro", SAN_FIERRO), ("Las Venturas", VENTURAS)):
        n = closed_part(g, place)
        check(n == 0, "on: no stars in %s (%d)" % (name, n))
    on_mission(g, 1)
    time.sleep(10)
    check("open=1" in state(g) and gone(g) and stars(g) == 0, "still open while a mission runs")
    on_mission(g, 0)
    g.send("openmap force off")
    time.sleep(6)
    check("open=0" in state(g) and stars(g) == 0 and gone(g), "off while in a closed part: time to drive back, the way is free")
    go_home(g)
    check(waitFor(lambda: there(g), 25), "home again: the roadblocks stand as before")
    check("stat=0" in state(g), "the story has not moved on")
    g.send("openmap force on")
    check(waitFor(lambda: gone(g), 10), "on again")
    before = roadblocks(g, 1)
    save_into_slot_2(g, None)
    check(roadblocks(g, 2) == before == ([1, 1], 0, 0), "a save made while it is on has the roadblocks and the closed map, as before")
    check(g.send("quicksave loadslot 2").startswith("ok") and waitFor(lambda: "last=[loaded]" in g.send("quicksave") and "open=1" in state(g) and gone(g), 60),
          "that save loaded while it is on: open there too")
    g.send("openmap force off")
    check(waitFor(lambda: there(g), 25), "off after the load: the roadblocks stand")


def with_guest(host, guest, check):
    def linked():
        return net(host).startswith("ok hosting") and net(guest).startswith("ok joined")

    check(waitFor(linked, 60), "host and guest are together")
    host.send("net rules 0")
    check(waitFor(lambda: "open=0" in state(guest), 10), "the rule off, no mod: closed for the guest")
    guest.send("openmap force on")
    time.sleep(4)
    check("open=0" in state(guest), "the guest's own mod opens nothing in the host's game")
    host.send("openmap force on")
    check(waitFor(lambda: "open=1" in state(host) and "open=1" in state(guest) and gone(guest), 10), "the host's mod opens it for both")
    n = closed_part(guest, SAN_FIERRO)
    check(n == 0, "no stars for the guest in San Fierro (%d)" % n)
    host.send("net leave")
    check(waitFor(lambda: net(guest).startswith("ok off"), 20) and "open=1" in state(guest), "the host leaves: the guest's own mod counts again")


def main():
    a = gamectl.hidden_parser(__doc__, 47850, keep=True, save="outside").parse_args()
    check = gamectl.Checks()
    mods = tempfile.mkdtemp(prefix="openmap_mods_")
    extra = {"host": {"SA_NET_HOST": str(PORT), "SA_NET_PLAYERS": "2"}, "guest": {"SA_NET_JOIN": "127.0.0.1:%d" % PORT}}

    def game(name, port, env):
        return gamectl.HiddenGame(a.exe, a.iso, a.data, port, keep=a.keep, prefix="openmap_%s_" % name, save=a.save,
                                  env=dict(env, SA_MODS_DIR=os.path.join(mods, name)))  # missing: the game writes the mod folder itself

    def up(g):
        g.wait()
        check(g.load_save(), "the save is loaded")
        g.send("trainer neverwanted 0")

    g = game("alone", a.port, {})
    try:
        up(g)
        played_alone(g, check)
    finally:
        g.close()
    pair = [game(name, a.port + 1 + i, dict(env, SA_NET_WAIT="1", SA_NET_CODE=CODE)) for i, (name, env) in enumerate(extra.items())]
    try:
        together(*[lambda g=g: up(g) for g in pair])
        with_guest(pair[0], pair[1], check)
    finally:
        for g in pair:
            g.close()
    if not a.keep:
        shutil.rmtree(mods, ignore_errors=True)
    print("%d failed" % len(check.fails))
    return 1 if check.fails else 0


if __name__ == "__main__":
    sys.exit(main())
