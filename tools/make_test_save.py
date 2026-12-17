#!/usr/bin/env python3
"""Makes the test saves of the private test-saves folder again from a disc image (the agent rules: 'Tests start OUTSIDE').

    python3 tools/make_test_save.py --exe build/sa --iso ISO [--port 49830] [--shots DIR]

One hidden run (PS2X_HIDDEN, PS2X_AUDIO_SIM) in an empty scratch data folder, a NEW game:
  1. the intro is skipped (as every tool does); the opening mission is still running then (script flag ONMISSION), so the
     player is wasted on purpose (`trainer health 0`): the game ends the mission and puts CJ outside the hospital in Los Santos;
  2. money 350, noon, sunny (weather 1), health full, no wanted level, on foot, area id 0;
  3. the GAME'S OWN save: the save screen (script command SHOW_SAVE_SCREEN, 03D8) driven through the pad: Return, slot 1, yes.
     No save bytes are written by this tool;
  4. only the save file the game wrote (`1  <title>.b`) is copied to <test-saves>/<name>/BASLUS-20946GTA50000/
     (icons, icon.sys and the folder file are not needed to load it: gamectl.place_test_save puts it into mc0 of a run's copy).
The same run then (this second part is written but has NOT been run yet) gives CJ weapons and $250000 and saves again: the test-saves folder's free-roam/ (no car: the game does
not save a car that was spawned on the street; cities stay closed).
Then verify it: python3 tools/make_test_save.py --verify --exe ... --iso ... (--name outside|free-roam: loads it in a new run and prints the state)."""
import argparse
import glob
import os
import shutil
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402

OUT = gamectl.TEST_SAVES


def mission(g):
    """True while the main script's ONMISSION flag is set (`coop` reports it)."""
    return "mission=1" in g.send("coop")


def status(g):
    return gamectl.reply_fields(g.send("trainer status"), 1)


def press(g, key, wait=1.5):
    g.send("press %s 150" % key)
    time.sleep(wait)


def save_through_pad(g, shots=None):
    """The save screen: Return (save game), Down + Return (slot 1; the cursor starts on Cancel), Down + Return (YES; the cursor
    starts on NO), then Return until the game is back (the 'Save Successful' / 'Save failed' screen: its message is in the after_yes picture)."""
    g.send("native 03D8")
    time.sleep(3)
    press(g, "Return", 3)
    press(g, "Down")
    press(g, "Return", 3)
    press(g, "Down")
    if shots:
        g.send("screenshot " + os.path.join(shots, "save_confirm.png"), 120)
    # the game's clock runs fast while the save screens are open (about 12 game minutes a second, trainer commands are not
    # served then): YES is pressed when the clock reads about noon, which is what the save then holds
    t0 = time.time()
    while time.time() - t0 < 200:
        hh, mm = (int(x) for x in status(g).get("time", "0:0").split(":"))
        if 11 * 60 + 35 <= hh * 60 + mm <= 12 * 60 + 5:
            break
        time.sleep(0.05)
    print("YES at clock", status(g).get("time"), flush=True)
    press(g, "Return", 6)
    if shots:
        g.send("screenshot " + os.path.join(shots, "after_yes.png"), 120)
    for _ in range(6):  # "Save Successful. Select OK to continue.": Return, as the screen says
        if " foot " in " %s " % g.send("ctx"):
            return True
        press(g, "Return")
    return " foot " in " %s " % g.send("ctx")


def keep_save(g, name):
    """Copies the one save file the game wrote on mc0 to <test-saves>/<name>/<card folder>/ (nothing else)."""
    card = os.path.join(g.data, "mc0", gamectl.CARD_FOLDER)
    files = glob.glob(os.path.join(card, "*.b"))
    if len(files) != 1 or os.path.getsize(files[0]) < 100000:
        sys.exit("error: expected one complete save file in %s, found %s" % (card, files))
    dst = os.path.join(OUT, name, gamectl.CARD_FOLDER)
    shutil.rmtree(os.path.join(OUT, name), ignore_errors=True)
    os.makedirs(dst)
    shutil.copy2(files[0], dst)
    print("saved:", os.path.join(dst, os.path.basename(files[0])), os.path.getsize(files[0]), "bytes", flush=True)


def make_saves(a):
    scratch = tempfile.mkdtemp(prefix="mts_data_")
    shots = os.path.abspath(a.shots) if a.shots else None
    if shots:
        os.makedirs(shots, exist_ok=True)
    try:
        with gamectl.HiddenGame(a.exe, a.iso, scratch, a.port, prefix="mts_", timeout=120, keep=a.keep) as g:
            g.boot()
            t0 = time.time()
            if not g.skip_cutscenes(900):  # (a busy machine is slow: the hidden runs queue for game slots)
                g.keep = True
                sys.exit("error: no player after the intro (scratch folder kept: %s)" % g.work)
            print("intro skipped after %.0f s" % (time.time() - t0), flush=True)
            if mission(g):
                g.send("trainer health 0")  # wasted: the opening mission ends, CJ wakes up outside the hospital
                time.sleep(10)
                t0 = time.time()
                while time.time() - t0 < 90 and (mission(g) or status(g).get("hp") != "100"):
                    time.sleep(3)
            if mission(g):
                sys.exit("error: a mission is still running")
            for name in ("outside", "free-roam"):
                if name == "free-roam":  # the same run: weapons and money on top, then the second save
                    g.send("trainer money set 250000")
                    for w, ammo in ((22, 200), (24, 100), (30, 300), (31, 300), (33, 50), (34, 30), (5, 1)):
                        g.send("trainer weapon %d %d" % (w, ammo))
                else:
                    g.send("trainer money set 350")
                g.send("trainer god 0")
                g.send("native 0110 0")  # CLEAR_WANTED_LEVEL
                g.send("trainer time 12 0 freeze")
                g.send("trainer weather 1")
                time.sleep(10)
                t0 = time.time()  # the hospital's hints hold CJ for 24 s after his first death: a save made meanwhile goes on with them at every load
                while time.time() - t0 < 60 and "why=[]" not in g.send("quicksave"):
                    time.sleep(1)
                st = status(g)
                area = g.area()
                print(name, "before the save:", st, "area", area, "mission", mission(g), flush=True)
                if area != 0 or st.get("hp") != "100":
                    sys.exit("error: not outside with full health: %s area %s" % (st, area))
                if shots:
                    g.send("screenshot " + os.path.join(shots, "before_save_%s.png" % name), 120)
                closed = save_through_pad(g, shots)
                keep_save(g, name)  # (the file is complete once the game says Save Successful)
                if not closed:
                    sys.exit("error: the save screen did not close")
    finally:
        shutil.rmtree(scratch, ignore_errors=True)


def load_and_report(a):
    scratch = tempfile.mkdtemp(prefix="mts_verify_")
    try:
        with gamectl.HiddenGame(a.exe, a.iso, scratch, a.port, prefix="mts_", timeout=120, save=a.name, keep=a.keep) as g:
            g.boot()
            print("state:", g.send("trainer status"), "| area", g.area(), "|", g.send("coop"), "|", g.send("ctx"), flush=True)
            if a.shots:
                os.makedirs(a.shots, exist_ok=True)
                g.send("screenshot " + os.path.join(os.path.abspath(a.shots), "loaded_%s.png" % a.name), 120)
    finally:
        shutil.rmtree(scratch, ignore_errors=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--exe", required=True)
    ap.add_argument("--iso", required=True)
    ap.add_argument("--name", default="outside", choices=("outside", "free-roam"), help="for --verify: which save to load")
    ap.add_argument("--port", type=int, default=49830)
    ap.add_argument("--shots", help="keep pictures here")
    ap.add_argument("--keep", action="store_true")
    ap.add_argument("--verify", action="store_true", help="only load the existing save and print the state")
    a = ap.parse_args()
    (load_and_report if a.verify else make_saves)(a)


if __name__ == "__main__":
    main()
