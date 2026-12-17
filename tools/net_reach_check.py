#!/usr/bin/env python3
"""A guest who finds nobody, and "Check connection" (docs/MULTIPLAYER.md "It does not connect"), with two hidden games: a guest (a phone,
2400x1080, by finger and then with a controller) and a host. A port that swallows everything stands in for a firewall; then it opens
and the guest gets in by itself. Small stand-ins answer as a full game, another version and a game without a code.

    python3 tools/net_reach_check.py --exe build/sa --iso GAME.iso --data EMPTY_FOLDER [--shots FOLDER]

It keeps away from the ports of a real game (SA_NET_FIND_PORT, port 7791). Not shown here: the questions of Windows, macOS and iOS, and real phones. The rules without a game: tools/net_check.py. Exits non-zero
when a check fails.
"""
import os
import socket
import struct
import sys
import tempfile
import threading
import time
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402
from net_phone_check import Controller, Fingers, mppageRows  # noqa: E402
from net_play_check import shotsArguments, waitFor  # noqa: E402

PORT, CODE = 7791, "ABCD2345"
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VERSION = open(os.path.join(ROOT, "VERSION"), encoding="utf-8").read().split()[0]
SILENCE, TIP = "No answer from your friend's game.", "Is your friend in the game now"


class StandIn:
    """a UDP port: swallows what comes, or answers a Look as a game of `version` with `players` of 2"""

    def __init__(self, port=0, version=None, players=1, name="Sweet", code=True):
        self.s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.s.bind(("127.0.0.1", port))
        self.port, self.version, self.players, self.heard = self.s.getsockname()[1], version, players, 0
        self.name, self.code = name, code
        self.s.settimeout(0.2)
        self.on = True
        threading.Thread(target=self.run, daemon=True).start()

    def run(self):
        while self.on:
            try:
                d, at = self.s.recvfrom(2048)
            except (socket.timeout, OSError):
                continue
            self.heard += 1
            if self.version and len(d) == 80 and d[6] == 9:  # Look -> Here (src/net/protocol.h)
                here = d[:6] + bytes([10, 0]) + bytes(4) + d[12:16] + struct.pack("<I", zlib.crc32(self.version.encode())) + bytes([self.players, 2, int(self.code), 0]) + self.name.encode().ljust(16, b"\0")
                self.s.sendto(here, at)

    def close(self):
        self.on = False
        time.sleep(0.3)
        self.s.close()


def main():
    a, check = shotsArguments(__doc__, 47960)
    guest = gamectl.HiddenGame(a.exe, a.iso, a.data, a.port, keep=a.keep, prefix="net_reach_guest_", save=a.save,
                               env={"SA_NET_FIND_PORT": "27777", "SA_UI_TOUCH": "1", "SA_UI_DPI": "400", "PS2X_HIDDEN_WINDOW": "2400x1080", "PS2X_CAPTURE_SIZE": "2400x1080"})
    host = None
    wall = StandIn(PORT)

    def picture(name, g=None):
        if a.shots:
            (g or guest).send("screenshot " + os.path.join(a.shots, name + ".png"))

    def head():
        return mppageRows(guest)[0]

    def rows():
        return mppageRows(guest)[1]

    def log(g):
        return open(g.log_path, errors="replace").read()

    def invite(port, version=VERSION):
        guest.send("mppage clip Join my San Andreas game (version %s) Address: 127.0.0.1:%d Code: %s" % (version, port, CODE))

    def verdict(press):
        press()
        waitFor(lambda: "Asking" not in rows()["Check connection"][1], 10)
        return rows()["Check connection"][1]

    try:
        guest.boot()
        guest.run("trainer god 1", "trainer neverwanted 1")
        f = Fingers(guest)
        guest.send("mppage open")
        time.sleep(1)
        f.tap(0.5, 0.97)  # the first touch: the menus take a finger's size
        check("Check connection" not in rows(), "nothing to check before there is an address")

        # ---- nobody hears the guest ----
        invite(PORT)
        check(f.row("Paste invite") and waitFor(lambda: "Joining" in head(), 5), "Paste invite joins")
        began = time.time()
        time.sleep(7)
        check("Joining" in head(), "seven seconds: still only Joining...")
        check(waitFor(lambda: SILENCE in head(), 8), "then the page says that nobody answers (%.0f s)" % (time.time() - began))
        check("It keeps trying." in head() and any(r.startswith(TIP) for r in rows()) and any("needs a yes" in r for r in rows()), "and what to check")
        check(SILENCE in log(guest), "who does not have the page open reads it too")
        picture("1_guest_no_answer")
        guest.send("mppage close")
        time.sleep(0.5)
        picture("2_guest_no_answer_playing")
        guest.send("mppage open")

        # ---- the port opens ----
        heard = wall.heard
        check(heard > 10, "the guest goes on asking (%d questions)" % heard)
        host = gamectl.HiddenGame(a.exe, a.iso, a.data, a.port + 1, keep=a.keep, prefix="net_reach_host_", save=a.save, env={"SA_NET_FIND_PORT": "27777"})
        host.boot()
        wall.close()
        host.send("net host 127.0.0.1:%d %s" % (PORT, CODE))
        check(waitFor(lambda: guest.send("net").startswith("ok joined"), 30), "the port opens: the guest is in by itself")
        check("You are in" in head() and not any(r.startswith(TIP) for r in rows()), "and the page has forgotten it")
        host.send("mppage open")
        time.sleep(1)
        check(mppageRows(host)[1]["Can friends reach you?"][1] == "Yes", "the host reads that friends reach it")
        picture("3_host_yes", host)
        f.row("Leave the game")
        check(f.row("Leave the game") and waitFor(lambda: guest.send("net").startswith("ok off"), 8), "the guest leaves")
        time.sleep(4)
        none = ("Nobody has asked yet", "Only mobile data", "No network", "No, the game is not allowed")  # the last three: what the device says of itself
        check(mppageRows(host)[1]["Can friends reach you?"][1] in none, "only this computer has asked: the host makes no claim (%s)" % mppageRows(host)[1]["Can friends reach you?"][1])
        picture("4_host_nobody_yet", host)

        # ---- the launcher finds the real game, and only its code is asked ----
        sys.argv[1:] = []  # launcher_hits reads the launcher's path from there
        from launcher_multiplayer_check import EXE, Run
        if os.path.exists(EXE):
            name = next(n for n, (_, v) in mppageRows(host)[1].items() if v == "You")
            with tempfile.TemporaryDirectory() as work:
                r = Run(work, "found")
                r.click("sheet:multiplayer-join", [name, "Start and join"], type_text=CODE, SA_NET_FIND_PORT=str(PORT))
                got = r.game_env() or {}
                check(got.get("SA_NET_JOIN", "").endswith(":%d" % PORT) and got.get("SA_NET_CODE") == CODE, "the launcher's Join page finds the running game and starts with its code")

        # ---- Check connection, by finger ----
        value = verdict(lambda: f.row("Check connection"))
        check(value.startswith("Reached, ") and value.endswith(" ms"), "a finger on Check connection: %s" % value)
        check(host.send("net").split("players=")[1].startswith("1 "), "the host has nobody new")
        picture("5_check_reached")

        # ---- and with a controller ----
        c = Controller(guest)
        for name, stand, want, shot in (("a full game", StandIn(version=VERSION, players=2), "Reached, but the game is full.", "6_check_full"),
                                        ("another version", StandIn(version="0.0.9"), "Reached, but your friend has another version.", "7_check_version"),
                                        ("a port that swallows everything", StandIn(), SILENCE, "8_check_no_answer"),
                                        ("a closed port", None, "Your friend's device answers, but no game is open", "9_check_no_game")):
            if stand is None:
                free = StandIn()
                free.close()
            invite((stand or free).port)
            c.row("Paste invite")  # joins; the address is the page's from then on
            time.sleep(1)
            if not guest.send("net").startswith("ok off"):
                guest.send("net leave")
                time.sleep(0.5)
            verdict(lambda: c.row("Check connection"))
            check(any(r.startswith(want) for r in rows()), "%s: %s" % (name, want))
            picture(shot)
            if stand:
                stand.close()

        # ---- a wrong code is told apart ----
        invite(PORT)
        guest.send("net join 127.0.0.1:%d WRONGONE" % PORT)
        check(waitFor(lambda: "The join code is wrong" in guest.send("net"), 10), "a wrong code: the player reads that, not that nobody answers")
        check(guest.alive() if hasattr(guest, "alive") else guest.proc.poll() is None, "the game runs on")
    finally:
        for g in (guest, host):
            if g:
                g.close()
        wall.on = False
    print("%d failed" % len(check.fails))
    return 1 if check.fails else 0


if __name__ == "__main__":
    sys.exit(main())
