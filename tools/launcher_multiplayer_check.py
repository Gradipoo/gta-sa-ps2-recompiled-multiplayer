#!/usr/bin/env python3
"""The launcher's Multiplayer panel (docs/LAUNCHER.md "Multiplayer"), driven like a mouse without a window: what Start and host /
Start and join give the game, that Play never carries any of it, the invite that is copied and shared, pasted and typed invites,
"Start without mods", the games in the home network (stand-ins on this computer, away from a real game's port), "Check connection",
and the button's place on Home in every language.

    python3 tools/launcher_multiplayer_check.py [path/to/GTASALauncher] [--keep DIR]

The game is a stand-in that writes down its environment. Everything runs on a scratch data home with made-up addresses; the real
clipboard and the system's share menu are never touched (SA_LAUNCHER_TEST_COPY / _CLIPBOARD / _SHARE). macOS and Linux.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402  Checks: the ok / FAIL lines
import launcher_hits as lh  # noqa: E402
from net_reach_check import StandIn  # noqa: E402

keep = lh.pop_option(sys.argv, "--keep")
EXE = lh.launcher_exe()
check = gamectl.Checks()
failures = check.fails
PHONE = ["--caps", "mobile", "--touch", "--safe-area", "47,0,34,0"]
LANGS = ["en"] + [l[:-5] for l in sorted(os.listdir(os.path.join(lh.ROOT, "launcher", "lang"))) if l.endswith(".lang") and l != "en.lang"]
INVITE = "Join my San Andreas game (version {})\nAddress: 192.168.1.20:7777 or 100.101.102.103:7778\nCode: ABCD2345"
VERSION = open(os.path.join(lh.ROOT, "VERSION"), encoding="utf-8").read().split()[0]


class Run:
    """One scratch data home with a stand-in game; run() is one launcher run."""

    def __init__(self, work, name):
        self.work, self.n = os.path.join(work, name), 0
        os.makedirs(self.work)
        self.env = lh.scratch_env(self.work, SA_LAUNCHER_SAVE_SETTINGS="1")
        self.home = self.env["SA_HOME"]
        for k in [k for k in self.env if k.startswith("SA_NET_") or k == "SA_MODS"]:
            del self.env[k]
        self.told = os.path.join(self.work, "game_env.txt")
        game = os.path.join(self.home, "sa")
        with open(game, "w") as f:
            f.write('#!/bin/sh\nenv > "%s.part" && mv "%s.part" "%s"\n' % (self.told, self.told, self.told))
        os.chmod(game, 0o755)

    def run(self, screen, script="", wait=1.0, size="1100x1000", args=(), **env):
        self.n += 1
        out = os.path.join(self.work, "run%02d" % self.n)
        cmd = [EXE, "--screenshot", out + ".png", "--screen", screen, "--demo", "playable", "--size", size, "--wait", str(wait), "--hits", out + ".hits"] + list(args)
        if script:
            cmd += ["--touch-script", script]
        r = subprocess.run(cmd, env=dict(self.env, **env), capture_output=True, text=True, timeout=300, cwd=self.work)
        if r.returncode:
            failures.append(f"{screen}: the launcher failed ({r.returncode}): {r.stderr.strip()[:200]}")
            return []
        return lh.read_hits(out + ".hits")

    def click(self, screen, labels, type_text=None, **kw):
        """Clicks the widgets `labels` one after the other; type_text goes in after the first of them."""
        script, t = "", 1.0
        before = {n: self.read(n) for n in ("sa.ini", "launcher.ini")}
        for i, label in enumerate(labels):
            self.restore(before)
            hits = self.run(screen, script, t + 0.3, **kw)
            h = lh.find_hit(hits, "Paste invite" if label == "#mp-invite" else label)
            if h is None:
                check(False, f"{screen}: {label!r} is there and takes a click")
                return []
            x, y = lh.center(h)
            if label == "#mp-invite":  # a text field is not in the hits: it is under the button
                y = round(h.y + h.h + 25)
            script = lh.join(script, lh.tap(x, y, t, hover=True))
            t += 0.5
            if i == 0 and type_text:
                script = lh.join(script, f"t:{type_text}@{t:g}")
                t += 0.5
        if os.path.exists(self.told):  # (the looks before the last click start nothing, but be sure)
            os.remove(self.told)
        self.restore(before)
        return self.run(screen, script, t + 1.0, **kw)

    def read(self, name):
        path = os.path.join(self.home, name)
        if not os.path.isfile(path):
            return None
        with open(path, "rb") as f:
            return f.read()

    def restore(self, files):
        """The settings as they were before a look clicked its way to the next widget."""
        for name, data in files.items():
            path = os.path.join(self.home, name)
            if data is not None:
                with open(path, "wb") as f:
                    f.write(data)
            elif os.path.exists(path):
                os.remove(path)

    def game_env(self):
        """The multiplayer variables and SA_MODS the stand-in got; None when no game was started."""
        for _ in range(40):
            if os.path.isfile(self.told):
                with open(self.told, encoding="utf-8", errors="replace") as f:
                    pairs = [l.rstrip("\n").split("=", 1) for l in f if "=" in l]
                return {k: v for k, v in pairs if k.startswith("SA_NET_") or k == "SA_MODS"}
            time.sleep(0.05)
        return None

    def ini(self, name):
        lines = (self.read(name) or b"").decode("utf-8").splitlines()
        return dict(l.strip().split("=", 1) for l in lines if "=" in l and not l.startswith("#"))


def check_starts(work):
    r = Run(work, "host")
    r.click("home", ["Multiplayer", "3", "Start and host"])
    got, code = r.game_env(), r.ini("sa.ini").get("net.code", "")
    check(bool(re.fullmatch("[2-9A-HJKMNP-Z]{8}", code)), "a join code is made once and kept in sa.ini (net.code)")
    check(got == {"SA_NET_HOST": "7777", "SA_NET_PLAYERS": "3", "SA_NET_CODE": code, "SA_NET_WAIT": "1", "SA_NET_FREEROAM": "1"}, f"Start and host gives the game {sorted(got or {})}")
    check(r.ini("sa.ini").get("net.players") == "3", "how many play is kept for the game's own page (net.players)")
    r.click("sheet:multiplayer", ["8", "Start and host"])
    check((r.game_env() or {}).get("SA_NET_PLAYERS") == "8" and r.ini("sa.ini").get("net.players") == "8", "eight players, the most there can be")
    r.click("home", ["Play"])
    check(r.game_env() == {}, "a normal Play after it carries nothing of it")
    r.click("home", ["Play"], SA_NET_HOST="7777", SA_NET_CODE="ABCD2345", SA_NET_PLAYERS="3", SA_NET_WAIT="1", SA_NET_FREEROAM="1", SA_MODS="0")
    check(r.game_env() == {}, "nor does Play in a launcher the game brought back (its environment is inherited)")
    r.click("home", ["Play"], SA_MODS="0")
    check(r.game_env() == {"SA_MODS": "0"}, "SA_MODS=0 that the player set stays")

    r.click("sheet:multiplayer", ["#mp-without-mods", "Start and host"])
    got = r.game_env() or {}
    check(got.get("SA_MODS") == "0" and got.get("SA_NET_CODE") == code, "Start without mods adds SA_MODS=0, the code stays the same")
    check(r.ini("launcher.ini").get("mp_without_mods") == "1", "the switch is remembered")
    r.click("home", ["Play"])
    check(r.game_env() == {}, "Play still has its mods then")
    r.click("sheet:multiplayer", ["My story save", "Start and host"])
    got = r.game_env() or {}
    check("SA_NET_FREEROAM" not in got and got.get("SA_NET_HOST") == "7777", "My story save starts the game without free roam")
    check(r.ini("launcher.ini").get("mp_own_save") == "1", "and is remembered")
    r.click("sheet:multiplayer", ["Free roam", "Start and host"])
    check((r.game_env() or {}).get("SA_NET_FREEROAM") == "1", "Free roam again")
    r.click("sheet:multiplayer", ["New code"])
    check(r.ini("sa.ini").get("net.code") not in ("", None, code), "New code makes another one")

    r = Run(work, "open")
    with open(os.path.join(r.home, "sa.ini"), "w") as f:
        f.write("# mine\ndefaults.version=99\nnet.code=off\nnet.players=2\naudio.volume=70\n")
    r.click("sheet:multiplayer", ["Start and host"])
    check(r.game_env() == {"SA_NET_HOST": "7777", "SA_NET_PLAYERS": "2", "SA_NET_WAIT": "1", "SA_NET_FREEROAM": "1"}, "a code switched off in the game stays off")
    check(r.ini("sa.ini").get("net.code") == "off" and r.ini("sa.ini").get("audio.volume") == "70", "and the player's other settings are untouched")


def check_joins(work):
    r = Run(work, "join")
    r.click("sheet:multiplayer-join", ["Paste invite", "Start and join"], SA_LAUNCHER_TEST_CLIPBOARD=INVITE.format(VERSION))
    want = {"SA_NET_JOIN": "192.168.1.20:7777,100.101.102.103:7778", "SA_NET_CODE": "ABCD2345", "SA_NET_WAIT": "1", "SA_NET_FREEROAM": "1"}
    check(r.game_env() == want, "Paste invite, Start and join: both addresses in the invite's order, and the code")
    ini = r.ini("sa.ini")
    check(ini.get("net.address") == "192.168.1.20:7777" and ini.get("net.joincode") == "ABCD2345", "the game's own page finds address and code (net.address, net.joincode)")
    r.click("sheet:multiplayer-join", ["Start and join"])
    check((r.game_env() or {}).get("SA_NET_JOIN") == "192.168.1.20:7777", "the friend of last time is still filled in")

    for what, text, address, code in (
            ("typed with a dash", "10.1.2.3 abcd-2345", "10.1.2.3:7777", "ABCD2345"), ("typed in two halves, with a port", "10.1.2.3:7780 ABCD 2345", "10.1.2.3:7780", "ABCD2345"),
            ("an address alone", "10.1.2.3", "10.1.2.3:7777", None)):
        r = Run(work, what.split(",")[0].replace(" ", "-"))
        r.click("sheet:multiplayer-join", ["#mp-invite", "Start and join"], type_text=text)
        got = r.game_env() or {}
        check(got.get("SA_NET_JOIN") == address and got.get("SA_NET_CODE") == code, what)

    r = Run(work, "chat")
    chat = '[21:04] pickle: "' + INVITE.format(VERSION).replace("\n", " ") + '" :) see you'
    r.click("sheet:multiplayer-join", ["Paste invite", "Start and join"], SA_LAUNCHER_TEST_CLIPBOARD=chat)
    check((r.game_env() or {}).get("SA_NET_CODE") == "ABCD2345", "an invite out of a chat, in one line with words around it")
    r = Run(work, "nothing")
    hits = r.click("sheet:multiplayer-join", ["Paste invite"], SA_LAUNCHER_TEST_CLIPBOARD="see you at nine")
    start = lh.find_all(hits, "Start and join", enabled=False)
    check(bool(start) and not any(h.on for h in start), "text without an invite: Start and join stays off")


FIND = 27777  # SA_NET_FIND_PORT: the owner of this computer may be playing on 7777


def check_finds(work):
    """the list of games: two hosts, one that is full, one of another version, one that disappears; a chosen one asks only for its code"""
    find = {"SA_NET_FIND_PORT": str(FIND)}
    r = Run(work, "find")
    hosts = [StandIn(FIND, VERSION, name="pickle16"), StandIn(FIND + 1, VERSION, name="Big Smoke", code=False), StandIn(FIND + 2, VERSION, players=2, name="Sweet"),
             StandIn(FIND + 3, "0.0.9", name="Ryder")]
    try:
        hits = r.run("sheet:multiplayer-join", wait=2.0, **find)
        on = {n: bool(lh.find_hit(hits, n)) for n in ("pickle16", "Big Smoke", "Sweet", "Ryder")}
        there = {n: bool(lh.find_all(hits, n, enabled=False)) for n in on}
        check(all(there.values()), "the page finds four games by itself")
        check(on["pickle16"] and on["Big Smoke"] and not on["Sweet"] and not on["Ryder"], "a full game and one of another version cannot be chosen")
        r.click("sheet:multiplayer-join", ["Big Smoke", "Start and join"], **find)
        got = r.game_env() or {}
        check(got.get("SA_NET_JOIN") == "127.0.0.1:%d" % (FIND + 1) and "SA_NET_CODE" not in got, "a game without a code: choose it and start")
        hits = r.click("sheet:multiplayer-join", ["pickle16"], **find)
        start = lh.find_all(hits, "Start and join", enabled=False)
        check(bool(start) and not any(h.on for h in start), "a game with a code: it does not start without one")
        r.click("sheet:multiplayer-join", ["pickle16", "Start and join"], type_text="abcd-2345", **find)
        got = r.game_env() or {}
        check(got.get("SA_NET_JOIN") == "127.0.0.1:%d" % FIND and got.get("SA_NET_CODE") == "ABCD2345", "the code's field has the focus: typed, and it starts")
        hits = r.run("sheet:multiplayer-join", size="390x844", args=PHONE, wait=2.0, **find)
        h = lh.find_hit(hits, "pickle16")
        check(h is not None and h.h >= 44, "on a phone a row is as high as a finger needs (%.0f)" % (h.h if h else 0))
        hosts[1].close()
        hits = r.run("sheet:multiplayer-join", wait=2.0, **find)
        check(not lh.find_all(hits, "Big Smoke", enabled=False) and bool(lh.find_hit(hits, "pickle16")), "a host that has gone is gone from the list")

        # ---- Check connection ----
        before = hosts[0].heard
        r.run("sheet:multiplayer-join", wait=1.0)
        check(hosts[0].heard == before, "a picture without SA_NET_FIND_PORT looks for nothing")
        hits = r.click("sheet:multiplayer-join", ["Paste invite", "Check connection"], SA_LAUNCHER_TEST_CLIPBOARD="127.0.0.1:%d ABCD2345" % FIND)
        check(hosts[0].heard > before and lh.find_hit(hits, "Check connection") is not None, "Check connection asks the invite's address")
        check(r.game_env() is None, "and starts nothing")
    finally:
        for h in hosts:
            h.on = False


def check_copies(work):
    r = Run(work, "copy")
    out = os.path.join(r.work, "copied.txt")
    r.click("sheet:multiplayer", ["Copy invite"], SA_LAUNCHER_TEST_COPY=out)
    text = open(out, encoding="utf-8").read() if os.path.isfile(out) else ""
    code = r.ini("sa.ini").get("net.code")
    check(text == f"Join my San Andreas game (version {VERSION})\nAddress: 192.168.1.20:7777 or 100.101.102.103:7777\nCode: {code}", "Copy invite: version, both addresses, the code")
    r.click("sheet:multiplayer-join", ["Paste invite", "Start and join"], SA_LAUNCHER_TEST_CLIPBOARD=text)
    check((r.game_env() or {}).get("SA_NET_CODE") == code, "and Paste invite reads it back")
    out = os.path.join(r.work, "shared.txt")
    if sys.platform == "darwin":
        r.click("sheet:multiplayer", ["Share..."], SA_LAUNCHER_TEST_SHARE=out)
        shared = open(out, encoding="utf-8").read() if os.path.isfile(out) else ""
        check(shared.startswith(text + "\n--file San Andreas invite.txt\n" + text + "\n"), "Share...: the same text for chats, a small text file for AirDrop")
        left = [n for n in os.listdir(tempfile.gettempdir()) if n.startswith("sa-invite-")]
        check(not left, "the file is gone when the launcher ends")
        print("note  this Mac: " + shared.strip().split("\n")[-1])
    else:
        check(lh.find_hit(r.run("sheet:multiplayer"), "Share...") is None, "no Share button where the system has no share menu")
    check(lh.find_hit(r.run("sheet:multiplayer", size="390x844", args=PHONE), "Share...") is None, "nor on a phone: Copy invite there")


def check_places(work):
    r = Run(work, "places")
    sideways = PHONE[:3] + ["--safe-area", "0,47,21,47"]
    for size, args in (("1100x700", []), ("760x460", []), ("390x844", PHONE), ("360x640", PHONE), ("844x390", sideways), ("667x375", PHONE[:3]), ("1180x820", PHONE[:3])):
        w, h = (int(v) for v in size.split("x"))
        bad = []
        for lang in LANGS:
            hits = r.run("home", size=size, args=args, SA_LANG=lang, wait=0.8)
            b = lh.find_hit(hits, LABEL[lang])
            if b is None:
                bad.append(f"{lang}: not there")
                continue
            over = [lh.shown(o.label) for o in hits if o is not b and lh.hits_overlap(b, o)]
            off = [lh.shown(o.label) for o in hits if o.x < -0.5 or o.x + o.w > w + 0.5 or o.y + o.h > h + 0.5]
            bad += [f"{lang}: over {over}"] * bool(over) + [f"{lang}: cut off {off}"] * bool(off)
        check(not bad, f"Home {size}, {len(LANGS)} languages: Multiplayer is there, over nothing, nothing cut off" + (f" ({'; '.join(bad)})" if bad else ""))


def button_labels():
    out = {}
    for lang in LANGS:
        with open(os.path.join(lh.ROOT, "launcher", "lang", lang + ".lang"), encoding="utf-8") as f:
            for line in f:
                if line.startswith("Multiplayer\t"):
                    out[lang] = line.rstrip("\n").split("\t")[1] or "Multiplayer"
    return out


LABEL = button_labels()


def main():
    if os.name == "nt":
        print("skip: the stand-in for the game is a shell script")
        return 0
    if not os.path.isfile(EXE):
        print("no launcher at", EXE, "(python3 tools/build.py --launcher)")
        return 2
    work = os.path.abspath(keep) if keep else tempfile.mkdtemp(prefix="mpcheck-")
    os.makedirs(work, exist_ok=True)
    try:
        check_starts(work)
        check_joins(work)
        check_finds(work)
        check_copies(work)
        check_places(work)
    finally:
        if not keep:
            shutil.rmtree(work, ignore_errors=True)
    print("%d failure(s)" % len(failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
