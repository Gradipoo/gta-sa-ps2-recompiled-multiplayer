#!/usr/bin/env python3
"""Hidden-run check of the Achievements page (src/game/sa_achievements_page.*, docs/UX_MENUS.md "Achievements page"): one silent hidden game
(tools/gamectl.py HiddenGame) against the local fake server (tests/achievements/fake_ra_server.py) with a made-up set of 300
achievements, 12 of them unlocked, hostile texts among them (tests/achievements/make_set.py). Made-up user, token and password only; the
real RetroAchievements is never contacted. The page is opened over the control channel (`achpage`) and through the two real ways in
(F2's first page, F5's Achievements tab), photographed at 1280x720, 4:3, a phone upright and a phone sideways (touch overlay on), and
the numbers it reports are checked: only the rows in view are drawn, badges are loaded on demand, the sign-in box is left out of
captures while the password is shown.

    python3 tools/achievements_page_check.py --exe build/sa --iso DISC.iso --shots DIR [--n 300] [--port 47981]

The pictures are for the eye (never commit them). Exits non-zero on a failed check."""
import argparse
import json
import os
import re
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "tests", "achievements"))
import gamectl  # noqa: E402

ROOT = os.path.abspath(os.path.join(HERE, ".."))
USER, TOKEN, PASSWORD = "FakePlayer", "FAKE0TOKEN7c1d0e", "fake-pass-9f3k-not-real"
FAILS = []


def check(ok, what):
    print(("ok   " if ok else "FAIL ") + what, flush=True)
    if not ok:
        FAILS.append(what)


class Fake:
    def __init__(self, set_file, unlocked):
        self.p = subprocess.Popen([sys.executable, "-I", os.path.join(ROOT, "tests", "achievements", "fake_ra_server.py"), "--set", set_file, "--unlocked", unlocked],
                                  stdout=subprocess.PIPE, text=True)
        self.port = int(self.p.stdout.readline().split()[1])

    def stop(self):
        self.p.terminate()
        try:
            self.p.wait(5)
        except subprocess.TimeoutExpired:
            self.p.kill()


def seed_signed_in(work, enabled=True):
    d = os.path.join(work, "achievements")
    os.makedirs(d, mode=0o700, exist_ok=True)
    fd = os.open(os.path.join(d, "token.dat"), os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w") as f:
        f.write("PRA1\n%s\n%s\n" % (USER, TOKEN))
    with open(os.path.join(d, "settings.ini"), "w") as f:
        f.write("enabled=%d\nrefused=0\nuser=%s\n" % (1 if enabled else 0, USER))


def page_fields(reply):
    return {k: v for k, v in re.findall(r"(\w+)=(\"[^\"]*\"|\[[^\]]*\]|[^ ]*)", reply)}


def page_state(g):
    return page_fields(g.send("achpage state", 30.0))


def wait_for_page(g, want=None, tries=60):
    for _ in range(tries):
        f = page_state(g)
        if f.get("open") == "1" and (want is None or want(f)):
            return f
        time.sleep(0.25)
    return page_state(g)


def take_shot(g, shots, name):
    time.sleep(0.6)
    g.send("screenshot " + os.path.join(shots, name + ".png"))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--exe", required=True)
    ap.add_argument("--iso", required=True)
    ap.add_argument("--shots", required=True)
    ap.add_argument("--n", type=int, default=300)
    ap.add_argument("--port", type=int, default=47981)
    ap.add_argument("--boot-timeout", type=float, default=900.0)
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()
    os.makedirs(a.shots, exist_ok=True)
    work = tempfile.mkdtemp(prefix="achpage_")
    set_file = os.path.join(work, "set.json")
    with open(set_file, "w") as f:
        subprocess.run([sys.executable, "-I", os.path.join(ROOT, "tests", "achievements", "make_set.py"), "-n", str(a.n)], stdout=f, check=True)
    srv = Fake(set_file, "every=25")
    data = os.path.join(work, "data")
    for d in ("mc0", "mc1", "cache"):
        os.makedirs(os.path.join(data, d))
    seed_signed_in(work)
    env = {"SA_ACHIEVEMENTS_SERVER": "http://127.0.0.1:%d" % srv.port, "PS2X_HIDDEN_WINDOW": "1280x720", "PS2X_CONTROL": "1"}
    try:
        with gamectl.HiddenGame(a.exe, a.iso, data, a.port, env=env, keep=a.keep, timeout=a.boot_timeout, copy_data=False, work=work, unset=("SA_HOME", "SA_ACHIEVEMENTS")) as g:
            g.boot(timeout=a.boot_timeout)
            g.send("menu close")
            t0 = time.time()
            while time.time() - t0 < 240:
                r = g.send("ach", 60.0)
                if "state=signed-in" in r and "achievements=%d" % a.n in r:
                    break
                time.sleep(1.0)
            check("achievements=%d" % a.n in r and "unlocked=%d" % (a.n // 25) in r, "the made-up set of %d is loaded, %d unlocked: %s" % (a.n, a.n // 25, re.sub(r"unlocked=\[[^\]]*\]", "", r)[:160]))
            g.send("poke 0x66b7b8 09", 30.0)  # the progress counters read 9 of 10: "almost there"
            time.sleep(2.0)
            g.send("touch viewport 1280 720")
            time.sleep(1.5)
            # ---- 1. the page, 16:9 ----
            g.send("achpage open")
            f = wait_for_page(g, lambda f: int(f.get("total", "0")) >= a.n - 1)
            print("  page:", f)
            check(f.get("open") == "1" and int(f.get("total", "0")) >= a.n - 1, "the page lists the set (%s rows)" % f.get("total"))
            check(0 < int(f.get("drawn", "0")) <= 14, "only the rows in view are drawn (%s of %s)" % (f.get("drawn"), f.get("total")))
            time.sleep(2.0)  # the badges of the rows in view arrive
            f = page_state(g)
            check(int(f.get("textures", "999")) <= 40, "badges are loaded on demand (%s textures for %s rows)" % (f.get("textures"), f.get("total")))
            take_shot(g, a.shots, "01_all_1280x720")
            g.send("achpage scroll 0.5")
            time.sleep(1.5)
            take_shot(g, a.shots, "02_scrolled_1280x720")
            g.send("achpage view locked")
            time.sleep(1.0)
            take_shot(g, a.shots, "03_locked_1280x720")
            g.send("achpage view unlocked")
            time.sleep(1.5)
            f = wait_for_page(g)
            check(f.get("view") == "unlocked" and int(f.get("shown", "0")) == a.n // 25, "the Unlocked filter shows %d rows" % (a.n // 25))
            take_shot(g, a.shots, "04_unlocked_1280x720")
            g.send("achpage view account")
            time.sleep(1.0)
            take_shot(g, a.shots, "05_account_1280x720")
            # ---- 2. the sign-in box ----
            g.send("achpage signin")
            time.sleep(0.5)
            g.send("achpage dummy")
            time.sleep(0.8)
            take_shot(g, a.shots, "06_signin_masked_1280x720")
            g.send("achpage show 1")
            time.sleep(0.8)
            f = page_state(g)
            check(f.get("show") == "1" and f.get("passlen") == "9", "the box shows the password in clear text (a placeholder), length %s" % f.get("passlen"))
            take_shot(g, a.shots, "07_signin_clear_hidden_from_capture")
            g.send("achpage cancel")
            time.sleep(0.5)
            f = page_state(g)
            check(f.get("form") == "0" and f.get("passlen") == "0", "cancel closes the box and the password buffer is empty")
            g.send("achpage close")
            time.sleep(0.5)
            # ---- 3. the two ways in: F2's first page, F5's tab ----
            g.send("menu ")
            time.sleep(1.0)
            take_shot(g, a.shots, "08_f2_first_page")
            g.send("menu close")
            g.send("trainer open achievements")
            time.sleep(1.0)
            take_shot(g, a.shots, "09_f5_rail_achievements")
            g.send("trainer tab rail")
            time.sleep(0.5)
            g.send("press Enter 150")  # Enter on the rail's Link tab opens the page
            time.sleep(1.0)
            f = page_state(g)
            check(f.get("open") == "1", "F5 > Achievements (Enter on the tab) opens the page")
            take_shot(g, a.shots, "09b_f5_opened_page")
            g.send("achpage close")
            time.sleep(0.8)
            g.send("trainer close")
            # ---- 4. other windows ----
            g.send("achpage open")
            g.send("achpage view all")
            for name, w, h, touch in (("10_4x3_1024x768", 1024, 768, False), ("11_phone_portrait_390x844", 390, 844, True), ("12_phone_landscape_844x390", 844, 390, True)):
                g.send("touch %s" % ("on" if touch else "off"))
                g.send("touch viewport %d %d" % (w, h))
                time.sleep(2.5)
                if touch:  # a finger on the first row: the page takes its compact touch layout, and the list keeps most of the room
                    g.send("touch down 0 0.5000 0.6000")
                    time.sleep(0.15)
                    g.send("touch up 0 0.5000 0.6000")
                    time.sleep(0.8)
                take_shot(g, a.shots, name)
                if touch:
                    drawn = int(page_state(g).get("drawn", 0))
                    check(drawn >= (3 if w > h else 8), "%dx%d, a finger: %d rows on the page" % (w, h, drawn))
                    g.send("achpage view account")
                    time.sleep(0.6)
                    take_shot(g, a.shots, name + "_account")
                    g.send("achpage view all")
                    g.send("achpage signin")
                    g.send("achpage dummy")
                    time.sleep(0.8)
                    take_shot(g, a.shots, name + "_signin")
                    g.send("achpage cancel")
                    time.sleep(0.4)
            g.send("touch off")
            g.send("touch viewport 1280 720")
            g.send("achpage close")
    finally:
        srv.stop()
    print("FAILED" if FAILS else "all ok")
    sys.exit(1 if FAILS else 0)


if __name__ == "__main__":
    main()
