#!/usr/bin/env python3
"""Hidden-run check of changing a mod's keys (docs/MODS.md "Changing a mod's keys", src/game/sa_modkeymap.*): SYNTHETIC mods only -
two CLEO mods made by tools/cleo_asm.py (key tests 0AB0 on F7, a chord Ctrl+X, pad 3 digits 2+6, a key in a variable, a typed word 0ADC)
and one Lua mod (keys.on F7), in a fresh game outdoors. No third-party mod, no file of yours is read or written.

    python3 tools/modkeymap_live.py --exe build/sa --iso game.iso [--data EMPTY_DIR] [--port 49430] [--keep]
    python3 tools/modkeymap_live.py ... --shots DIR [--phone | --size 1024x768]   the menu pages as pictures (the checks run too)

One hidden, silent game in a scratch folder (tools/gamectl.py HiddenGame; an empty data folder = a new game, outdoors). Checked: before /
after a change; a chord with one key changed; a word given a key; two mods that share a key with different changes; a Lua mod; reset (one key,
a whole mod); the mod switched off and on and replaced (an update): the change stays; a damaged modkeys.ini; "Press now"; keys pressed while a
menu is open never reach a script; the capture ("Choose another key") through the menu; the first-use notice (once). Exit code 1 on a failure."""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import gamectl  # noqa: E402
import modkeys_live  # noqa: E402

check = gamectl.Checks("  ")

CLEO = """\
0002 @+start
:start
03A4 'KEYTST%(tag)s'
0001 100
:wait_player
0001 100
00D6 0
0256 0
004D @wait_player
0006 @6 0
:loop
0001 0
; F7 (0AB0 with a literal key)
00D6 0
0AB0 118
004D @a0
0AB3 %(s0)d 1
0002 @a1
:a0
0AB3 %(s0)d 0
:a1
; Ctrl + X: two tests in one condition (a chord)
00D6 1
0AB0 17
0AB0 88
004D @b0
0AB3 %(s1)d 1
0002 @b1
:b0
0AB3 %(s1)d 0
:b1
; pad 3 buttons 2 + 6 (the touch zones: digit keys)
00D6 1
00E1 3 2
00E1 3 6
004D @c0
0AB3 %(s2)d 1
0002 @c1
:c0
0AB3 %(s2)d 0
:c1
; a key kept in a variable (F9)
0006 @5 120
00D6 0
0AB0 @5
004D @d0
0AB3 %(s3)d 1
0002 @d1
:d0
0AB3 %(s3)d 0
:d1
; a typed word, counted
00D6 0
0ADC "HELLO"
004D @e1
0A8E @6 1 @6
0AB3 %(s4)d @6
:e1
0002 @loop
"""

LUA = """\
N, M = 0, 0
keys.on("F7", function() N = N + 1 end)
keys.on("F8", function() M = M + 1 end)
"""


def make_key_mods(root):
    """The three synthetic mods under `root`: returns their folders."""
    out = []
    for name, tag, base in (("KeyA", "A", 0), ("KeyB", "B", 10)):
        d = os.path.join(root, name)
        os.makedirs(d)
        open(os.path.join(d, "mod.ini"), "w").write("[mod]\nname=Key Test %s\nauthor=Tester\nversion=1.0\ndescription=Synthetic mod for the key change check.\n"
                                                      "keys = F7:Open the test menu\n" % tag)
        src = os.path.join(root, "k%s.txt" % tag)
        open(src, "w").write(CLEO % {"tag": tag, "s0": base, "s1": base + 1, "s2": base + 2, "s3": base + 3, "s4": base + 4})
        subprocess.check_call([sys.executable, os.path.join(HERE, "cleo_asm.py"), src, os.path.join(d, "keyscript.cs")])
        out.append(d)
    d = os.path.join(root, "LuaK")
    os.makedirs(os.path.join(d, "scripts"))
    open(os.path.join(d, "mod.ini"), "w").write("[mod]\nname=Lua Key Test\nauthor=Tester\nversion=1.0\n")
    open(os.path.join(d, "scripts", "main.lua"), "w").write(LUA)
    out.append(d)
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    gamectl.add_hidden_args(ap, 49430, data_help="an EMPTY data dir (default: a new empty one); the run starts outdoors from the test save", required=False, save="outside")
    ap.add_argument("--shots", help="folder for the menu pictures")
    ap.add_argument("--phone", action="store_true", help="a 390x844 touch window (an upright phone)")
    ap.add_argument("--size", help="window size WxH (default 1280x720; 1024x768 is 4:3)")
    ap.add_argument("--launcher-file", help="a modkeys.ini the launcher changed (a LuaK F7 rule): the game must read it and act on it")
    ap.add_argument("--no-checks", action="store_true", help="only the pictures")
    a = ap.parse_args()
    if not a.exe or not a.iso:
        sys.exit("--exe and --iso are needed")
    busy = "port 47615 is the one you play with: pick another" if a.port == 47615 else "port %d already answers" % a.port if gamectl.available(a.port) else ""
    if busy:
        sys.exit(busy)
    scratch = tempfile.mkdtemp(prefix="modkeymap_live_")
    data = a.data or os.path.join(scratch, "newdata")
    os.makedirs(data, exist_ok=True)
    mods = make_key_mods(os.path.join(scratch, "src"))
    work = os.path.join(scratch, "work")
    os.makedirs(work)
    # the first-use notice must fire for these mods: the file says the older mods were seen already
    open(os.path.join(work, "modkeys.ini"), "w").write("seeded = 1\n")
    size = "390x844" if a.phone else a.size or "1280x720"
    env = {"PS2X_CONTROL": "1", "PS2X_HIDDEN_WINDOW": size}
    if a.phone:
        env.update({"SA_UI_TOUCH": "1", "SA_UI_DPI": "163"})
    tag = "phone" if a.phone else size
    if a.shots:
        os.makedirs(a.shots, exist_ok=True)
    keyfile = os.path.join(work, "modkeys.ini")
    try:
        with gamectl.HiddenGame(a.exe, a.iso, data, a.port, mods=mods, env=env, work=work, copy_data=True, ini_lines=["defaults.version=5"], ini_env=True,
                                keep=True, timeout=60.0, save=a.save) as g:
            if not g.wait(900):
                sys.exit("the game did not answer")
            if not g.wait_player(600):
                sys.exit("no player")
            time.sleep(4)
            run(g, a, keyfile, tag)
    finally:
        pass
    print("scratch kept: %s" % scratch if check.fails else "")
    if not check.fails:
        shutil.rmtree(scratch, ignore_errors=True)
    print("%d failed" % len(check.fails) if check.fails else "all passed")
    return 1 if check.fails else 0


def run(g, a, keyfile, tag):
    def slots():
        r = g.send("cleo shared")
        return {int(k): int(v) for k, v in re.findall(r"(\d+)=(-?\d+)", r)}

    def hold(keys, then, ms=0.8):
        """Hold `keys`, wait, read the shared slots, let go: then(slots)."""
        for k in keys:
            g.send("key %s down" % k)
        time.sleep(ms)
        s = slots()
        for k in reversed(keys):
            g.send("key %s up" % k)
        time.sleep(0.4)
        return s

    def cmd(c):
        r = g.send(c)
        print("  %s -> %s" % (c[:90], r[:160]), flush=True)
        return r

    def lua(code):
        r = g.send("lua exec LuaK " + code)
        time.sleep(0.3)
        print("  lua %s -> %s" % (code[:50], r[:100]), flush=True)
        return r

    def shot(name):
        if a.shots:
            path = os.path.join(a.shots, "%s_%s.png" % (tag, name))
            g.send("screenshot " + path)
            time.sleep(0.5)
            print("  shot", path, flush=True)

    def rows():
        return modkeys_live.rows_of(g)

    lst = cmd("cleo list")
    check("keyscript.cs" in lst, "both CLEO scripts run")
    base = slots()
    check(all(base.get(i, 0) == 0 for i in (0, 1, 2, 3, 10, 11, 12, 13)), "nothing pressed: every key slot is 0")

    if not a.no_checks:
        # ---- before any change ----
        s = hold(["F7"], None)
        check(s.get(0, 0) == 1 and s.get(10, 0) == 1, "F7 reaches both mods' scripts (0AB0)")
        s = hold(["Ctrl", "X"], None)
        check(s.get(1, 0) == 1 and s.get(11, 0) == 1, "the chord Ctrl+X works (two tests)")
        s = hold(["2", "6"], None)
        check(s.get(2, 0) == 1, "pad 3 buttons 2+6 read the digit keys 2 and 6")
        s = hold(["F9"], None)
        check(s.get(3, 0) == 1, "a key held in a variable (F9) works")
        before, beforeB = slots().get(4, 0), slots().get(14, 0)
        for ch in "HELLO":
            g.send("key %s down" % ch)
            time.sleep(0.25)
            g.send("key %s up" % ch)
            time.sleep(0.25)
        time.sleep(0.6)
        hitsA, hitsB = slots().get(4, 0) - before, slots().get(14, 0) - beforeB
        check(hitsA == 1 and hitsB == 1, "typing the word counts once for each script waiting for it (%d, %d)" % (hitsA, hitsB))
        cmd("lua list")
        lua("return 1")
        n_before = int(lua("return N").split()[-1])
        for _ in range(2):
            g.send("press F7 150")
            time.sleep(0.3)
        check(int(lua("return N").split()[-1]) == n_before + 2, "Lua keys.on(F7) fired twice before any change")
        # the first-use notice: noted once for each mod that asked for a key
        st = cmd("modkeymap list")
        check("notified;KeyA" in st and "notified;KeyB" in st and "notified;LuaK" in st, "the first-use notice was shown (and noted) once per mod")
        check("rules=0 active=0" in st, "nothing changed yet: active=0 (no cost per frame)")

        # ---- a change: F7 -> K for mod A only ----
        check(cmd("modkeymap set KeyA;keyscript.cs;k;F7;K").startswith("ok"), "set F7 -> K for KeyA")
        s = hold(["F7"], None)
        check(s.get(0, 0) == 0 and s.get(10, 0) == 1, "after: F7 no longer reaches KeyA, still reaches KeyB (two mods, one key, different changes)")
        s = hold(["K"], None)
        check(s.get(0, 0) == 1 and s.get(10, 0) == 0, "after: K reaches KeyA only")
        check(cmd("modkeymap set KeyB;keyscript.cs;k;F7;pad:l1+r1").startswith("ok"), "set F7 -> pad L1+R1 for KeyB (a pad combination)")
        s = hold(["F7"], None)
        check(s.get(10, 0) == 0, "KeyB: F7 is free now (its change is a pad combination)")

        # ---- a chord with one key changed ----
        cmd("modkeymap set KeyA;keyscript.cs;k;X;Y")
        s = hold(["Ctrl", "Y"], None)
        check(s.get(1, 0) == 1, "chord: Ctrl+Y does what Ctrl+X did (one key changed, Ctrl as it was)")
        s = hold(["Ctrl", "X"], None)
        check(s.get(1, 0) == 0, "chord: Ctrl+X does nothing for KeyA now")
        s = hold(["Ctrl", "X"], None)
        check(s.get(11, 0) == 1, "chord: KeyB's own Ctrl+X still works")
        # pad 3 digits: 2 -> M
        cmd("modkeymap set KeyA;keyscript.cs;k;2;M")
        s = hold(["M", "6"], None)
        check(s.get(2, 0) == 1, "pad 3 zones: M + 6 does what 2 + 6 did")
        s = hold(["2", "6"], None)
        check(s.get(2, 0) == 0 and s.get(12, 0) == 1, "pad 3 zones: 2 + 6 no longer fires KeyA, still fires KeyB")
        # a key in a variable: F9 -> N
        cmd("modkeymap set KeyA;keyscript.cs;k;F9;N")
        s = hold(["N"], None)
        check(s.get(3, 0) == 1, "a key held in a variable is changed by the value asked at run time (F9 -> N)")
        s = hold(["F9"], None)
        check(s.get(3, 0) == 0 and s.get(13, 0) == 1, "... and F9 reaches only KeyB")
        # a word: HELLO -> J
        cmd("modkeymap set KeyA;keyscript.cs;w;HELLO;J")
        c0, d0 = slots().get(4, 0), slots().get(14, 0)
        g.send("press J 200")
        time.sleep(0.7)
        c1, d1 = slots().get(4, 0), slots().get(14, 0)
        check(c1 == c0 + 1 and d1 == d0, "word: J fires HELLO once for KeyA only (%d -> %d, KeyB %d -> %d)" % (c0, c1, d0, d1))
        # Lua: F7 -> K
        cmd("modkeymap set LuaK;;l;F7;K")
        n0 = int(lua("return N").split()[-1])
        g.send("press F7 150")
        time.sleep(0.4)
        check(int(lua("return N").split()[-1]) == n0, "Lua: F7 does nothing after the change")
        g.send("press K 150")
        time.sleep(0.4)
        check(int(lua("return N").split()[-1]) == n0 + 1, "Lua: K fires the handler registered for F7")
        check("true" in lua("return keys.down('F7') == false"), "Lua: keys.down('F7') follows the change (K up: false)")
        g.send("key K down")
        time.sleep(0.4)
        check("true" in lua("return keys.down('F7')"), "Lua: keys.down('F7') is true while K is held")
        g.send("key K up")

        # ---- menu open: nothing reaches a script ----
        g.send("trainer open mods")
        time.sleep(0.8)
        g.send("key K down")
        time.sleep(0.6)
        s = slots()
        g.send("key K up")
        check(s.get(0, 0) == 0, "a menu is open: the changed key K does not reach the script")
        g.send("trainer close")
        time.sleep(0.5)

        # ---- the stored file ----
        txt = open(keyfile).read()
        check("modkey.KeyA|keyscript%2Ecs|k|F7.t = K" in txt, "the change is in modkeys.ini")

        # ---- switched off and on, and replaced (an update) ----
        cmd("mods disable KeyA")
        time.sleep(1.5)
        check("modkey.KeyA|" in open(keyfile).read(), "mod switched off: the change is kept")
        cmd("mods enable KeyA")
        time.sleep(3)
        s = hold(["K"], None)
        check(s.get(0, 0) == 1, "mod switched on again: K still reaches it")
        cmd("mods disable KeyA")
        time.sleep(1.5)
        moddir = os.path.join(g.data, "mods", "KeyA")
        keep = open(os.path.join(moddir, "mod.ini")).read()
        shutil.rmtree(moddir)
        shutil.copytree(os.path.join(os.path.dirname(os.path.dirname(keyfile)), "src", "KeyA"), moddir)
        open(os.path.join(moddir, "mod.ini"), "w").write(keep.replace("version=1.0", "version=2.0"))
        cmd("mods enable KeyA")
        time.sleep(3)
        s = hold(["K"], None)
        check(s.get(0, 0) == 1, "the mod replaced by a new version: the change stays")

        # ---- Press now ----
        cmd("modkeymap press KeyA;keyscript.cs;k;F7")
        seen = 0
        for _ in range(40):
            seen = max(seen, slots().get(0, 0))
            if seen:
                break
            time.sleep(0.05)
        check(seen == 1, "Press now: the script sees F7 for a moment")
        time.sleep(1.0)
        check(slots().get(0, 0) == 0 and slots().get(10, 0) == 0, "... and only for that script, then it lets go")
        g.send("press J 200")  # (the mod was started again above: its counter starts over, so count from here)
        time.sleep(0.7)
        c0 = slots().get(4, 0)
        cmd("modkeymap press KeyA;keyscript.cs;w;HELLO")
        time.sleep(1.2)
        print("  word press: slot4 %d -> %d; %s" % (c0, slots().get(4, 0), g.send("modkeymap list")[:120]), flush=True)
        check(slots().get(4, 0) == c0 + 1, "Press now on a word: fires it once")

        # ---- reset ----
        cmd("modkeymap reset KeyA;keyscript.cs;k;F7")
        s = hold(["F7"], None)
        check(s.get(0, 0) == 1, "reset F7: the mod's own key again")
        s = hold(["K"], None)
        check(s.get(0, 0) == 0, "reset F7: K does nothing any more")
        cmd("modkeymap resetmod KeyA")
        cmd("modkeymap resetmod KeyB")
        cmd("modkeymap resetmod LuaK")
        time.sleep(0.3)
        st = cmd("modkeymap list")
        check("rules=0 active=0" in st, "reset all: no rule, active=0")
        s = hold(["Ctrl", "X"], None)
        check(s.get(1, 0) == 1 and s.get(11, 0) == 1, "after reset: Ctrl+X works for both")

        # ---- damaged file ----
        cmd("modkeymap set KeyB;keyscript.cs;k;F7;L")
        with open(keyfile, "a") as fh:
            fh.write("modkey.broken = 1\n\x01 garbage\nmodkey.A|f|q|F7.t = K\n")
        time.sleep(1.2)
        st = cmd("modkeymap list")
        check("rules=1" in st and "damaged=2" in st, "a damaged file: bad lines skipped (damaged=2), the good rule kept")
        s = hold(["L"], None)
        check(s.get(10, 0) == 1, "... and it still works")
        cmd("modkeymap resetmod KeyB")

        # ---- the capture through the menu ----
        g.send("trainer open mods")
        time.sleep(0.8)
        cmd("modkeymap capture KeyA;keyscript.cs;k;F7")
        time.sleep(0.4)
        shot("capture_wait")
        g.send("press Q 150")  # taken by the capture, not by the menu
        time.sleep(0.8)
        st = cmd("modkeymap list")
        check("KeyA;keyscript.cs;k;F7;Q" in st and "capture=0" in st, "capture: the next key (Q) becomes the rule")
        g.send("trainer close")
        cmd("modkeymap resetmod KeyA")

        # ---- a file the launcher wrote (modkeys.ini of the launcher's Keys section: a rule for LuaK's F7 it stepped to another key) ----
        if a.launcher_file:
            text = open(a.launcher_file).read()
            m = re.search(r"^modkey\.LuaK\|\|l\|F7\.t = (\S+)", text, re.M)
            check(m is not None, "the launcher's file holds the LuaK rule")
            if m:
                target = m.group(1)
                with open(keyfile, "w") as f:
                    f.write(text)  # the game reads it again when it changes on disk
                time.sleep(2.0)
                st = cmd("modkeymap list")
                check("LuaK;;l;F7;%s" % target in st, "the game reads the launcher's rule (F7 -> %s)" % target)
                n0 = int(lua("return N").split()[-1])
                g.send("press F7 150")
                time.sleep(0.4)
                check(int(lua("return N").split()[-1]) == n0, "launcher's rule: F7 does nothing")
                g.send("press %s 150" % target)
                time.sleep(0.4)
                check(int(lua("return N").split()[-1]) == n0 + 1, "launcher's rule: %s reaches the mod as F7" % target)
                cmd("modkeymap resetmod LuaK")

    # ---- the pages (pictures; also checks the rows) ----
    cmd("modkeymap set KeyA;keyscript.cs;k;F7;K")
    cmd("modkeymap set KeyA;keyscript.cs;w;HELLO;pad:l1+cross")
    g.send("trainer open mods")
    time.sleep(1.0)
    g.send("trainer tab content")
    time.sleep(0.6)
    g.send("trainer goto Key Test A")
    time.sleep(1.0)
    page = rows()
    print("mod page:", page[:20], flush=True)
    check("Keys" in page, "the mod's page has a Keys row")
    shot("01_mod_page")
    g.send("trainer goto Key Test A/Keys")
    time.sleep(1.0)
    kp = rows()
    print("keys page:", kp[:20], flush=True)
    check("F7" in kp or "Keys" in kp, "the Keys page lists the mod's keys")
    check(any("HELLO" in r for r in kp), "the Keys page lists the typed word")
    shot("02_keys_page")
    g.send("trainer goto Key Test A/Keys/F7")
    time.sleep(1.0)
    one = rows()
    print("key page:", one[:20], flush=True)
    check("Choose another key" in one and "Reset" in one, "the key's page has Choose another key and Reset")
    shot("03_key_page")
    g.send("trainer close")
    time.sleep(0.5)
    g.send("trainer open mods")
    time.sleep(1.0)
    g.send("trainer tab content")
    time.sleep(0.5)
    g.send("trainer goto Mod keys")
    time.sleep(1.2)
    mk = rows()
    print("mod keys page:", mk[:20], flush=True)
    check("Mod keys" in mk, "the Mod keys page opens")
    shot("04_mod_keys")
    g.send("modkeymap capture KeyA;keyscript.cs;k;F7")
    time.sleep(0.5)
    shot("05_capture")
    g.send("modkeymap cancel")
    g.send("trainer close")
    cmd("modkeymap resetmod KeyA")


if __name__ == "__main__":
    sys.exit(main())
