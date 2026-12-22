#!/usr/bin/env python3
"""Hidden-run check of what a CLEO script shows and locks (docs/CLEO.md "Cleanup", "A PC script's own version test").

Two self-made scripts (tests/cleo/menu.txt, holds.txt; no mod of yours) run in a hidden game that starts from the outside test
save: a menu script in the shape PC compilers give it must not open at the start, opens with its key and with its gamepad
button and closes again; a script that is stopped while it has a menu open, the controls locked and the player frozen gives all
of it back, as does one that is stopped by hand.

    python3 tools/cleo_holds_live.py --exe build/sa --iso ISO --data DATA [--port N] [--out DIR] [--old]

--out DIR: screenshots. --old: SA_CLEO_PC_VERSION=0 and SA_CLEO_UNDO_HOLDS=0, the behaviour before; the same checks then fail (to
see that they can). Exits non-zero on a failure.
"""
import os
import re
import sys
import tempfile
import time

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
import cleo_asm  # noqa: E402
import gamectl  # noqa: E402

MENUS_IN_USE = 0x0066C83C  # the two "in use" bytes of the game's menus (gp + 0x174C: DELETE_MENU's function 0x52C340 tests and clears them)


def make_mod(folder):
    """the test mod: both scripts assembled"""
    mod = os.path.join(folder, "Holds Test")
    os.makedirs(mod)
    with open(os.path.join(mod, "mod.ini"), "w") as fh:
        fh.write("[mod]\nname=Holds Test\n")
    for name in ("menu", "holds"):
        with open(os.path.join(TOOLS, "..", "tests", "cleo", name + ".txt")) as src, open(os.path.join(mod, name + ".cs"), "wb") as out:
            out.write(cleo_asm.assemble(src.read()))
    return mod


def menus_open(g):
    word = int(g.send("trainer peek %X" % MENUS_IN_USE).split()[1], 16)
    return (word & 0xFF != 0) + (word >> 8 & 0xFF != 0)


def check_holds(g, check, shot):
    shared = lambda g: gamectl.cleo_shared(g.send("cleo shared"))  # noqa: E731
    ctl = lambda: shared(g).get(42, 0)  # noqa: E731  IS_PLAYER_CONTROL_ON, as the menu script last saw it
    check(menus_open(g) == 0 and shared(g).get(41, 0) == 0, "no menu at the start (menus %d, opened %s times)" % (menus_open(g), shared(g).get(41, 0)))
    check(ctl() == 1, "the player has the controls")
    shot("start")
    g.send("press Backslash 200")
    time.sleep(1.5)
    check(menus_open(g) == 1 and shared(g).get(40) == 1, "the key opens the menu")
    shot("key_open")
    g.send("press Triangle 300")
    time.sleep(1.5)
    check(menus_open(g) == 0 and ctl() == 1, "the button closes it, the controls are back")
    g.send("pad2 on")
    g.send("pad2 hold 800")
    time.sleep(0.4)
    g.send("pad2 hold 0")
    time.sleep(1.5)
    check(menus_open(g) == 1 and shared(g).get(41) == 2, "the gamepad's D-pad down opens it after the gamepad was used (opened %s times)" % shared(g).get(41))
    shot("pad_open")
    g.send("cleo stop Holds Test/menu.cs")
    time.sleep(1.5)
    check(menus_open(g) == 0, "stopped by hand with its menu open: the menu is gone")
    g.send("pad2 off")
    g.send("cleo reload Holds Test")
    time.sleep(2.0)
    check(ctl() == 1, "and the controls are back (asked by the script started again)")
    g.send("press LeftBracket 200")
    time.sleep(2.0)
    s = shared(g)
    check(s.get(50) == 1 and menus_open(g) == 1 and s.get(42, 0) == 0, "the second script holds a menu and the controls (%d menu, control %s)" % (menus_open(g), s.get(42, 0)))
    shot("held")
    time.sleep(5.0)
    check("holds.cs" in g.send("cleo list") and menus_open(g) == 0 and ctl() == 1, "it was stopped for a fault: no menu, the controls are back")
    shot("after_stop")
    spot = lambda: [float(v) for v in re.search(r"pos=(-?[\d.]+),(-?[\d.]+)", g.send("trainer status")).groups()]  # noqa: E731
    before = spot()
    g.send("key W down")
    time.sleep(2.0)
    g.send("key W up")
    after = spot()
    check(abs(after[0] - before[0]) + abs(after[1] - before[1]) > 2.0, "the player can walk again (%s -> %s)" % (before, after))
    print("cleo log:\n  " + g.send("cleo log 60").replace(" ;; ", "\n  "))


def main():
    old = "--old" in sys.argv
    if old:
        sys.argv.remove("--old")
    ap = gamectl.hidden_parser(__doc__, 47911, save="outside")
    ap.add_argument("--out", default="")
    a = ap.parse_args()
    check = gamectl.Checks()
    with tempfile.TemporaryDirectory(prefix="cleo_holds_") as tmp:
        env = {"SA_TRAINER_DEBUG": "1"}
        if old:
            env.update(SA_CLEO_PC_VERSION="0", SA_CLEO_UNDO_HOLDS="0")
        with gamectl.HiddenGame(a.exe, a.iso, a.data, a.port, mods=[make_mod(tmp)], env=env, prefix="cleo_holds_", save=a.save) as g:
            g.boot()

            def shot(name):
                if a.out:
                    os.makedirs(a.out, exist_ok=True)
                    g.send("screenshot " + os.path.join(os.path.abspath(a.out), name + ".png"), 120)

            check(g.save_state() == "loaded", "the test save loaded")
            check_holds(g, check, shot)
    print("%d failure(s)" % len(check.fails))
    sys.exit(1 if check.fails else 0)


if __name__ == "__main__":
    main()
