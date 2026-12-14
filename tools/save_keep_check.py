#!/usr/bin/env python3
"""Saves that stand alone on the card survive the next save (a hidden game; docs/PS2RECOMP_PATCHES.md, PS2X_MC_KEEP_SAVES).

    python3 tools/save_keep_check.py --exe build/sa --iso GAME.iso --data DATA_FOLDER [--shots FOLDER]

The test save is one file without the icons the game keeps next to it, as after importing a single save. The game takes such a folder for
broken and clears it at the next save. This saves into slot 2 and looks whether slot 1 is still the same file; then it saves over slot 2,
which must replace it and nothing else. Exits non-zero when a save is lost.
"""
import argparse
import glob
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402

OPEN_SAVE_MENU = "native 03D8"


def saved_bytes(game):
    return {os.path.basename(f): open(f, "rb").read() for f in glob.glob(os.path.join(game.data, "mc0", gamectl.CARD_FOLDER, "*"))}


def save_into_slot_2(game, shot):
    def key(name, wait=1.0):
        game.send("press %s 150" % name)
        time.sleep(wait)

    game.send(OPEN_SAVE_MENU)
    time.sleep(3)
    key("Shift", 2)
    for _ in range(7):  # the list opens on Cancel
        key("Up", 0.5)
    key("Shift", 2)
    key("Up")
    key("Shift", 8)
    if shot:
        game.send("screenshot " + os.path.abspath(shot))
    key("Enter", 4)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in ("--exe", "--iso", "--data"):
        ap.add_argument(name, required=True)
    ap.add_argument("--port", type=int, default=47831)
    ap.add_argument("--shots", help="pictures of the save screen go here")
    a = ap.parse_args()
    failed = []

    def check(good, what):
        print("ok  " if good else "FAIL", what, flush=True)
        if not good:
            failed.append(what)

    shot = (lambda n: os.path.join(a.shots, n)) if a.shots else (lambda n: None)
    game = gamectl.HiddenGame(a.exe, a.iso, a.data, a.port, prefix="keep_", save="outside")
    try:
        before = saved_bytes(game)
        check(len(before) == 1 and list(before)[0].startswith("1"), "the card holds one save and nothing else: %s" % sorted(before))
        game.boot()
        save_into_slot_2(game, shot("first.png"))
        first = saved_bytes(game)
        check(any(n.startswith("2") for n in first), "the game saved into slot 2: %s" % sorted(first))
        check("icon.sys" in first, "and made the folder's own files")
        check(all(first.get(n) == d for n, d in before.items()), "slot 1 is still there, the same to the byte")
        save_into_slot_2(game, shot("second.png"))
        second = saved_bytes(game)
        check(sorted(second) == sorted(first), "saving over slot 2 leaves the same files")
        check([n for n in second if n.endswith(".b") and second[n] != first.get(n)] == [n for n in second if n.startswith("2")], "and only slot 2 changed")
    finally:
        game.close()
    print("%d failed" % len(failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
