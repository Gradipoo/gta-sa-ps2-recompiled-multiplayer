#!/usr/bin/env python3
"""The Multiplayer page by finger, and the touch controls' button to it (docs/CONTROLS.md "Touch controls"), with one hidden game and a stand-in
for the friend (tests/net/net_test.cpp, guest): no button alone; host from the page; the button is there, opens the page over the game and out of
another menu, closes it; the friend is let in and the race menu opened with it; the button goes with the game's end.

    python3 tools/mp_button_check.py --exe build/sa --iso ISO --data DIR --phone [--shots FOLDER]

Without --phone: the pages in a window, for the pictures. The button's place on every screen: tools/touch_check.py.
"""
import os
import re
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402
import headless  # noqa: E402
import net_check  # noqa: E402
from net_phone_check import Fingers, mppageRows  # noqa: E402
from net_play_check import field, firstPage, page, pressRow, row, shotsArguments, shownView, waitFor  # noqa: E402

PORT = 7777


def main():
    a, check = shotsArguments(__doc__, 47990)
    tester = headless.build_test("net_check", net_check.SOURCES, **net_check.BUILD)
    size = "1280x720" if not a.phone else "2400x1080"
    env = {"SA_NET_FIND_PORT": "27777", "SA_NET_OPEN": "0", "SA_NET_MEET": "http://127.0.0.1:9", "PS2X_HIDDEN_WINDOW": size, "PS2X_CAPTURE_SIZE": size}
    if a.phone:
        env.update(SA_UI_TOUCH="1", SA_UI_DPI="400")
    friend = None
    with gamectl.HiddenGame(a.exe, a.iso, a.data, a.port, keep=a.keep, prefix="mp_button_", save=a.save, env=env) as g:
        def picture(name):
            if a.shots:
                time.sleep(0.4)
                g.send("screenshot " + os.path.join(a.shots, ("phone_" if a.phone else "desktop_") + name + ".png"))
                time.sleep(0.4)

        def button():
            """a tap on the button; False when it is not there"""
            if not g.send("touch down 1 @top:multiplayer").startswith("ok"):
                return False
            time.sleep(0.12)
            g.send("touch up 1 @top:multiplayer")
            time.sleep(0.8)
            return True

        def comes(code):
            return subprocess.Popen([tester, "guest", "127.0.0.1:%d" % PORT, code.replace("-", ""), "Ryder", field(g, "version")], stdout=subprocess.PIPE, text=True)

        try:
            g.boot()
            g.run("trainer god 1", "trainer neverwanted 1", "trainer weather 1", "trainer time 12 0 freeze")
            time.sleep(6)
            if not a.phone:
                g.send("mppage open")
                time.sleep(0.6)
                picture("1_start")
                for label, name in (("More", "2_more"), ("Host a game", "3_host")):
                    check(pressRow(g, label), label)
                    picture(name)
                    firstPage(g)
                page(g, "Start the game")
                picture("4_invite")
                friend = comes(row(g, "Copy the join code")[-9:])  # the secret is its second half
                check(waitFor(lambda: "Let Ryder" in g.send("mppage state"), 20), "somebody asks")
                time.sleep(1)
                picture("5_asks")
                page(g, "Let Ryder")
                waitFor(lambda: field(g, "players") != "1", 10)
                time.sleep(1)
                firstPage(g)
                picture("6_together")
                for label, name in (("Race, fight and more", "7_games"), ("Host settings", "8_settings")):
                    check(pressRow(g, label), label)
                    picture(name)
                    firstPage(g)
                return 1 if check.fails else 0

            f = Fingers(g)
            check(not button(), "alone: no button")
            picture("0_alone")
            before = g.send("touch down 2 @top:settings")
            g.send("touch cancel 2 @top:settings")
            g.send("mppage open")
            time.sleep(0.8)
            f.tap(0.5, 0.97)  # the first touch: the menus take a finger's size
            picture("1_start")
            first = list(mppageRows(g)[1])
            check(first[:4] == ["Paste invite", "Join with a code", "Host a game", "More"] and len(first) <= 6, "the first page is short: %s" % ", ".join(first))
            check(f.tapRow("More") and {"Your name", "Join by address"} <= set(mppageRows(g)[1]), "More: the name, an address")
            picture("2_more")
            f.tap(*f.places()["back"])
            check(shownView(g) == 0, "the arrow at the top leads back")
            check(f.tapRow("Host a game") and {"Players", "Join code", "Ask me before somebody joins", "Trainer and cheats"} <= set(mppageRows(g)[1]), "Host a game: who, how many, the rules")
            picture("3_host")
            check(f.tapRow("Start the game for others") and waitFor(lambda: g.send("net").startswith("ok hosting"), 10), "hosting")
            check("Copy invite" in mppageRows(g)[1], "and the page shows how a friend gets in")
            code = row(g, "Copy the join code")
            check(re.fullmatch(r"[2-9A-Z]{4}(-[2-9A-Z]{4}){3}", code), "a join code of 16 letters and digits (%s)" % code)
            check(f.tapRow("Copy the join code") and g.send("mppage clip").strip().endswith(code), "a tap copies it and nothing else")
            code = code[-9:]  # the secret alone, for the stand-in
            picture("4_invite")
            check("addresses" in f.places() or f.tapRow("Copy invite") and "Code: " in g.send("mppage clip"), "a tap copies the invite")
            f.tap(*f.places()["close"])
            check(shownView(g) is None, "closed")
            time.sleep(1)
            picture("5_button")
            check(g.send("touch down 2 @top:settings") == before, "the gear has not moved for the button")
            g.send("touch cancel 2 @top:settings")
            check(button() and shownView(g) == 0, "the button opens the page over the game")
            check(button() and shownView(g) is None, "and closes it")
            for menu in ("settings", "trainer", "saves"):
                g.send("overlay open " + menu)
                time.sleep(1)
                check(button() and waitFor(lambda: shownView(g) == 0, 3) and not re.search(r"\b%s[= ]1" % menu, g.send("overlay list")), "out of %s: the page, and nothing behind it" % menu)
                check(button() and waitFor(lambda: shownView(g) is None, 2), "closed, back in the game")

            friend = comes(code)
            check(waitFor(lambda: "up=1" in g.send("askcard"), 20), "a friend comes: the message over the game")
            picture("6_asked")
            check(button() and "Let Ryder" in g.send("mppage state"), "the button leads to the question")
            f.row("Invite a friend")
            check("Let Ryder" in g.send("mppage state"), "which is on the other pages too")
            time.sleep(1)
            firstPage(g)
            check(f.row(next((r for r in mppageRows(g)[1] if r.startswith("Let Ryder")), "Let Ryder")) and waitFor(lambda: any(r.startswith("Ryder #") for r in mppageRows(g)[1]), 10), "let in by finger")
            time.sleep(1)
            picture("7_together")
            check(f.tapRow("Race, fight and more"), "the games in one list: %s" % ", ".join(mppageRows(g)[1]))
            picture("8_games")
            check(f.tapRow("Race each other") and waitFor(lambda: g.send("lua exec multiplayer-race return ui.isOpen()") == "ok true", 6), "the race menu: three taps from the street")
            picture("9_race_menu")
            f.tap(*map(float, g.send("lua button Race close").split()[1:3]))
            check(waitFor(lambda: g.send("lua exec multiplayer-race return ui.isOpen()") == "ok false", 3), "closed by finger")
            time.sleep(1)
            check(button() and f.tapRow("Host settings"), "the host's choices")
            picture("10_settings")
            check(f.tapRow("Lock the game") and f.value("Lock the game") == "On", "locked by finger")
            f.row("End the game")
            check(f.row("End the game") and waitFor(lambda: g.send("net").startswith("ok off"), 8), "two taps end the game")
            f.tap(*f.places()["close"])
            time.sleep(0.5)
            check(not button(), "and the button is gone")
            g.send("touch edit on")
            time.sleep(1)
            check(g.send("touch down 3 @top:multiplayer").startswith("ok"), "in the layout editor it is there, to be moved")
            g.send("touch cancel 3 @top:multiplayer")
            picture("11_editor")
            g.send("touch edit off")
        finally:
            if friend:
                friend.kill()
    print("%d failed" % len(check.fails))
    return 1 if check.fails else 0


if __name__ == "__main__":
    sys.exit(main())
