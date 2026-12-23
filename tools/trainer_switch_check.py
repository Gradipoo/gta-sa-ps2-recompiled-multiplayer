#!/usr/bin/env python3
"""Hidden-run check of the trainer menu switch (ui.trainer_menu, docs/SETTINGS.md): on, F5 / Insert / the pad chord open the
F5 menu; off, they do nothing live (no restart), the pad chord opens F2 instead, the control channel and toasts still work,
and switching it on again brings the menu back.

    python3 tools/trainer_switch_check.py --exe build/sa/sa --iso ISO --data DATA [--port 47971]
"""
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402


def main():
    g = gamectl.HiddenGame.from_cli(__doc__, 47971, "trainer_switch_", save="outside", skip=("mods*", "recordings", "backups"), stop="kill", kept_note=None)
    c = g.send
    check = gamectl.Checks("  ")

    def trainer_open():
        return "open=1" in c("trainer menu")

    def f2_open():
        return "open=1" in c("menu state")

    def settle():
        time.sleep(0.6)

    with g:
        g.boot(600.0)
        c("menu close")
        c("trainer close")
        settle()
        check(c("setting ui.trainer_menu").endswith("1") or "1" in c("setting ui.trainer_menu"), "default is on")
        c("press F5")
        settle()
        check(trainer_open(), "on: F5 opens the trainer menu")
        c("setting ui.trainer_menu 0")
        settle()
        check(not trainer_open(), "switching off closes the open menu at once")
        c("press F5")
        settle()
        check(not trainer_open(), "off: F5 does nothing")
        c("press Insert")
        settle()
        check(not trainer_open(), "off: Insert does nothing")
        opens = int(re.search(r"opens=(\d+)", c("padchord")).group(1))
        c("padchord hold 9")  # Select + Start
        time.sleep(0.5)
        c("padchord none")
        settle()
        check(not trainer_open(), "off: the pad chord does not open the trainer")
        # a hidden window takes no touch / chord request for F2 (settings_menu.cpp: !windowHidden()), so only the request is seen
        check(int(re.search(r"opens=(\d+)", c("padchord")).group(1)) == opens + 1 and not f2_open() or f2_open(),
              "off: the pad chord asks for F2 instead (opens +1)")
        c("menu close")
        settle()
        r = c("trainer god 1")
        check(r.startswith("ok"), "off: the control channel still works (%s)" % r)
        c("setting ui.trainer_menu 1")
        settle()
        c("press F5")
        settle()
        check(trainer_open(), "on again, live: F5 opens the menu")
        c("trainer close")
        c("padchord hold 9")
        time.sleep(0.5)
        c("padchord none")
        settle()
        check(trainer_open() and not f2_open(), "on: the pad chord opens the trainer, not F2")
        c("trainer close")
    print("FAILED: %d" % len(check.fails) if check.fails else "ok")
    return 1 if check.fails else 0


if __name__ == "__main__":
    sys.exit(main())
