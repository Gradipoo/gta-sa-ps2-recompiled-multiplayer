#!/usr/bin/env python3
"""The launcher's Achievements page against the fake local server (tests/achievements/fake_ra_server.py), with made-up accounts only.
Never contacts retroachievements.org, never opens a window (the launcher's offscreen --screenshot mode), and never touches the real
data home: every run has its own scratch SA_HOME / HOME (tools/launcher_hits.py scratch_env).

    python3 tools/launcher_achievements_check.py [LAUNCHER] [--keep DIR]

Checks (each a fresh data home and a fresh fake server): sign in good / wrong password / no network / too many tries / server trouble /
cancel (and quitting with a request pending does not hang) / sign out / an expired token / the keys (Tab, Enter, Paste) / off = nothing
sent / opening the page starts no session (no startsession, no ping, no hardcore list) / the list from a 300-entry set with hostile texts /
nothing of the made-up password or token in any file the launcher wrote (the token only in its store).
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import launcher_hits as lh  # noqa: E402

ROOT = os.path.dirname(HERE)
SERVER = os.path.join(ROOT, "tests", "achievements", "fake_ra_server.py")
MAKE_SET = os.path.join(ROOT, "tests", "achievements", "make_set.py")
USER, PASSWORD, TOKEN = "FakePlayer", "fake-pass-9f3k-not-real", "FAKE0TOKEN7c1d0e"
failures = []


def check(ok, text):
    print(("ok    " if ok else "FAIL  ") + text)
    if not ok:
        failures.append(text)


class Fake:
    def __init__(self, set_file=None, unlocks=""):
        cmd = [sys.executable, "-I", SERVER] + (["--set", set_file] if set_file else []) + (["--unlocked", unlocks] if unlocks else [])
        self.p = subprocess.Popen(cmd, stdout=subprocess.PIPE, text=True)
        self.port = int(self.p.stdout.readline().split()[1])
        self.url = "http://127.0.0.1:%d" % self.port

    def ctl(self, api, mode):
        urllib.request.urlopen(urllib.request.Request(self.url + "/__ctl", ("api=%s&mode=%s" % (api, mode)).encode()), timeout=5).read()

    def log(self):
        return json.loads(urllib.request.urlopen(self.url + "/__log", timeout=5).read())

    def reset(self):
        urllib.request.urlopen(urllib.request.Request(self.url + "/__reset", b""), timeout=5).read()

    def stop(self):
        self.p.terminate()
        try:
            self.p.wait(5)
        except subprocess.TimeoutExpired:
            self.p.kill()


class Run:
    """One scratch data home; launcher runs in it."""

    def __init__(self, exe, scratch, server_url, enabled=True, lang="en"):
        self.exe, self.scratch, self.server_url, self.lang = exe, scratch, server_url, lang
        self.env = lh.scratch_env(scratch, SA_ACHIEVEMENTS_SERVER=server_url, SA_LANG=lang, SA_LAUNCHER_TEST_CLIPBOARD=PASSWORD)
        self.home = self.env["SA_HOME"]
        self.dir = os.path.join(self.home, "achievements")
        if enabled:
            os.makedirs(self.dir, exist_ok=True)
            with open(os.path.join(self.dir, "settings.ini"), "w") as f:
                f.write("enabled=1\n")
        self.n = 0
        self.outputs = []
        seed = os.path.join(os.path.dirname(scratch), "_doctor")  # the launcher's first-run self check takes ~10 s: its answer is kept for the next run
        if os.path.isdir(seed):
            for f in os.listdir(seed):
                shutil.copy(os.path.join(seed, f), self.home)

    def shot(self, name, screen="sheet:achievements", size="1100x700", script="", extra=(), wait="3", hits=False, timeout=240, theme=None):
        out = os.path.join(self.scratch, name + ".png")
        cmd = [self.exe, "--screenshot", out, "--screen", screen, "--size", size, "--wait", wait, "--state"] + list(extra)
        if theme:
            cmd += ["--theme", theme]
        if script:
            cmd += ["--touch-script", script]
        hits_file = os.path.join(self.scratch, name + ".hits")
        if hits:
            cmd += ["--hits", hits_file]
        t0 = time.time()
        p = subprocess.run(cmd, env=self.env, capture_output=True, text=True, timeout=timeout)
        took = time.time() - t0
        self.outputs.append(p.stdout + p.stderr)
        state = ""
        for line in p.stdout.splitlines():
            if "sheet=" in line and "ach=" in line:
                state = line
        seed = os.path.join(os.path.dirname(self.scratch), "_doctor")
        if not os.path.isdir(seed):
            names = [f for f in os.listdir(self.home) if f.startswith("inputs_hash_")]
            if names:
                os.makedirs(seed, exist_ok=True)
                for f in names:
                    shutil.copy(os.path.join(self.home, f), seed)
        h = lh.read_hits(hits_file) if hits and os.path.isfile(hits_file) else []
        return out, state, h, took

    def field(self, hits, which):
        """The centre of a field of the sign-in form on a desktop window (the fields take the mouse by position): the Show button sits at
        the right end of the password field, the user name's field is one row above it."""
        show = lh.find_hit(hits, "Show")
        if not show:
            return None
        x, y = round(show.x - 120), round(show.y + show.h / 2)
        return (x, y) if which == "pass" else (x, y - 52)

    def sign_in(self, name, user=USER, password=PASSWORD, how="button", size="1100x700", extra=(), wait="3"):
        _, _, h, _ = self.shot(name + "-layout", hits=True, size=size, extra=extra)
        u, p = self.field(h, "user"), self.field(h, "pass")
        if how == "keys":  # click the user field, type, Tab to the password, Paste (the test clipboard), Enter
            script = lh.join(lh.tap(*u, 0.5, hover=True), "t:%s\t@0.9" % user, "t:\x16@1.1", "t:\n@1.4")
        else:
            go = lh.find_hit(h, "Sign in", enabled=False)
            script = lh.join(lh.tap(*u, 0.5, hover=True), "t:%s@0.8" % user, lh.tap(*p, 1.0, hover=True), "t:%s@1.3" % password,
                             lh.tap(*lh.center(go), 1.6, hover=True))
        return self.shot(name, script=script, extra=extra, wait=wait, size=size)

    def token_file(self):
        return os.path.join(self.dir, "token.dat")

    def settings(self):
        try:
            return open(os.path.join(self.dir, "settings.ini")).read()
        except OSError:
            return ""


def make_due(run):
    """The kept list is older than the refresh interval (a page opened again within 3 minutes asks for nothing)."""
    meta = os.path.join(run.dir, "catalog", "meta.ini")
    lines = [("fetched=1000" if l.startswith("fetched=") else l) for l in open(meta).read().splitlines()]
    open(meta, "w").write("\n".join(lines) + "\n")


def secret_search(run, extra_texts=()):
    """The made-up password and token in every file below the scratch folder (and the launcher's own output): the password nowhere;
    the token only in its store (token.dat)."""
    bad = []
    for root, _, files in os.walk(run.scratch):
        for f in files:
            p = os.path.join(root, f)
            try:
                data = open(p, "rb").read()
            except OSError:
                continue
            if PASSWORD.encode() in data:
                bad.append("password in " + p)
            if TOKEN.encode() in data and os.path.basename(p) != "token.dat":
                bad.append("token in " + p)
    for text in list(run.outputs) + list(extra_texts):
        if PASSWORD in text:
            bad.append("password in the launcher's output")
        if TOKEN in text:
            bad.append("token in the launcher's output")
    return bad


def main():
    args = sys.argv[1:]
    keep = lh.pop_option(args, "--keep")
    pics_only = "--pictures-only" in args
    no_pics = "--no-pictures" in args
    keys_only = "--keys-only" in args
    args = [a for a in args if a not in ("--pictures-only", "--no-pictures", "--keys-only")]
    exe = lh.launcher_exe([sys.argv[0]] + args)
    if not os.path.isfile(exe):
        print("no launcher at " + exe)
        return 2
    scratch_root = keep or tempfile.mkdtemp(prefix="ach_launcher_")
    os.makedirs(scratch_root, exist_ok=True)
    set_file = os.path.join(scratch_root, "set300.json")
    with open(set_file, "w") as f:
        subprocess.run([sys.executable, "-I", MAKE_SET, "-n", "300"], check=True, stdout=f)
    runs = []

    def fresh(name, enabled=True, set_file_=set_file, unlocks="10001,10002,10004,10011", lang="en"):
        fake = Fake(set_file_, unlocks)
        r = Run(exe, os.path.join(scratch_root, name), fake.url, enabled, lang)
        runs.append((r, fake))
        return r, fake

    try:
        if keys_only:
            run_keys(fresh)
            pics_only, no_pics = False, True
        elif not pics_only:
            run_checks(fresh, runs, scratch_root)
        if not no_pics and not keys_only:
            run_pictures(fresh, scratch_root)
        for run, _ in runs:
            bad = secret_search(run)
            check(not bad, "secret search in %s" % os.path.basename(run.scratch) + ("" if not bad else ": " + "; ".join(bad)))
    finally:
        for _, fake in runs:
            fake.stop()
        if not keep:
            shutil.rmtree(scratch_root, ignore_errors=True)
    print("\n%s" % ("ALL OK" if not failures else "%d FAILED" % len(failures)))
    return 1 if failures else 0


def run_checks(fresh, runs, scratch_root):
    if True:
        # ---- sign in, good -------------------------------------------------------------------------------------------------
        r, fake = fresh("good")
        _, st, _, _ = r.sign_in("good")
        check(os.path.isfile(r.token_file()) and "user=%s" % USER in r.settings(), "sign in good: a token is kept, the user name in settings.ini")
        check("ach=signed-in" in st, "sign in good: the page is signed in (%s)" % st.split("ach=")[-1])
        log = fake.log()
        apis = [e["api"] for e in log]
        check("login2" in apis and any(e["api"] == "login2" and e["has_password"] for e in log), "sign in good: the password went to login2")
        # the page's list: the second run is a signed-in start
        _, st, _, _ = r.shot("good-list")
        log = fake.log()
        apis = [e["api"] for e in log]
        check("achievementsets" in apis and "unlocks" in apis, "the list: the set and the unlocks were asked for")
        check(not any(a in apis for a in ("startsession", "ping", "awardachievement", "gameid")), "the list: no game session (no startsession / ping / award)")
        check(all(e.get("h") == "0" for e in log if e["api"] == "unlocks"), "the list: casual unlocks only (h=0)")
        check("list=300" in st, "the list: 300 entries read (%s)" % st.split("list=")[-1].split()[0])
        r.shot("good-home", screen="home")          # Home's one quiet line (signed in)
        r.shot("good-settings", screen="sheet:settings")  # Settings > Achievements
        # a second opening within a few minutes asks for nothing more
        n = len(fake.log())
        r.shot("good-list2")
        check(len(fake.log()) == n + 1 or len([e for e in fake.log()[n:] if e["api"] in ("achievementsets", "unlocks")]) == 0,
              "the list: opened again at once, the kept answer is shown (no new set / unlock request)")
        check(os.path.isdir(os.path.join(r.dir, "catalog")) and TOKEN.encode() not in open(os.path.join(r.dir, "catalog", "sets.json"), "rb").read(),
              "the list is kept for offline viewing (no token in it)")

        # ---- offline: the kept list is shown ----------------------------------------------------------------------------------
        fake.stop()
        runs[-1] = (r, fake)
        r.env["SA_ACHIEVEMENTS_SERVER"] = "http://127.0.0.1:9"  # nothing listens there
        make_due(r)  # the kept answer is old enough for a refresh
        _, st, _, _ = r.shot("good-offline")
        check("list=300" in st and "listfail=no-network" in st, "offline: the kept list of 300 stays, the state says no network (%s)" % st.split("ach=")[-1])
        bad = secret_search(r)
        check(not bad, "secret search after the good sign-in, the list and offline" + ("" if not bad else ": " + "; ".join(bad)))

        # ---- sign in, wrong password / too many / server trouble / no network ----------------------------------------------------
        r, fake = fresh("bad")
        _, st, _, _ = r.sign_in("bad", password="wrong-pass-not-real")
        check(not os.path.exists(r.token_file()) and "fail=wrong-credentials" in st, "sign in wrong password: nothing kept, 'wrong credentials' (%s)" % st.split("ach=")[-1])
        for mode, want in (("429", "too-many-tries"), ("500", "server-trouble")):
            r, fake = fresh("mode" + mode)
            fake.ctl("login2", mode)
            _, st, _, _ = r.sign_in("mode" + mode)
            check(not os.path.exists(r.token_file()) and "fail=" + want in st, "sign in with the server answering %s: %s (%s)" % (mode, want, st.split("ach=")[-1]))
        r, fake = fresh("nonet")
        r.env["SA_ACHIEVEMENTS_SERVER"] = "http://127.0.0.1:9"
        _, st, _, _ = r.sign_in("nonet")
        check(not os.path.exists(r.token_file()) and "fail=no-network" in st, "sign in with no network: 'no network' (%s)" % st.split("ach=")[-1])

        # ---- cancel; quitting with a request pending does not hang -------------------------------------------------------------
        r, fake = fresh("cancel")
        fake.ctl("login2", "slow")  # the made-up server waits 30 s
        _, h, _ = None, None, None
        _, _, h, _ = r.shot("cancel-layout", hits=True)
        u, p = r.field(h, "user"), r.field(h, "pass")
        go = lh.find_hit(h, "Sign in", enabled=False)
        script = lh.join(lh.tap(*u, 0.5, hover=True), "t:%s@0.8" % USER, lh.tap(*p, 1.0, hover=True), "t:%s@1.3" % PASSWORD, lh.tap(*lh.center(go), 1.6, hover=True))
        # (a) quit while the sign-in is pending: the run ends by itself through the 'busy' wait, so stop the wait early with a short real-time cap
        t0 = time.time()
        try:
            out, st, _, took = r.shot("cancel-quit", script=script, wait="2.5", timeout=150)
            check(True, "quitting with a sign-in pending: the launcher ended (%.1f s)" % took)
        except subprocess.TimeoutExpired:
            check(False, "quitting with a sign-in pending: the launcher did not end in 150 s")
        # (b) Cancel: the second step finds the Cancel button
        r2, fake2 = fresh("cancel2")
        fake2.ctl("login2", "slow")
        _, _, h, _ = r2.shot("cancel2-layout", hits=True)
        u, p = r2.field(h, "user"), r2.field(h, "pass")
        go = lh.find_hit(h, "Sign in", enabled=False)
        # the Cancel button appears at the place of the form's first row; its place is the one of 'Cancel' in a signing-in picture
        _, _, h2, _ = r2.shot("cancel2-signingin", screen="sheet:achievements-signingin", hits=True)
        cancel = lh.find_hit(h2, "Cancel")
        script = lh.join(lh.tap(*u, 0.5, hover=True), "t:%s@0.8" % USER, lh.tap(*p, 1.0, hover=True), "t:%s@1.3" % PASSWORD,
                         lh.tap(*lh.center(go), 1.6, hover=True), lh.tap(*lh.center(cancel), 2.4, hover=True))
        out, st, _, took = r2.shot("cancel2", script=script, wait="3.5", timeout=150)
        check("ach=signed-out" in st and not os.path.exists(r2.token_file()), "Cancel: back to the form, nothing kept (%s, %.1f s)" % (st.split("ach=")[-1].split()[0], took))
        bad = secret_search(r2)
        check(not bad, "secret search after Cancel")

        # ---- sign out, an expired token ---------------------------------------------------------------------------------------
        r, fake = fresh("signout")
        r.sign_in("signout")
        _, _, h, _ = r.shot("signout-layout", hits=True)
        out_btn = lh.find_hit(h, "Sign out")
        check(out_btn is not None, "signed in: the page has Sign out")
        if out_btn:
            _, st, _, _ = r.shot("signout", script=lh.tap(*lh.center(out_btn), 0.8, hover=True))
            check(not os.path.exists(r.token_file()) and "ach=signed-out" in st, "Sign out: the token is gone, signed out (%s)" % st.split("ach=")[-1].split()[0])
            check(not os.path.isdir(os.path.join(r.dir, "catalog")), "Sign out: the kept list of this player is gone too")
        r, fake = fresh("expired")
        r.sign_in("expired")
        fake.ctl("login2", "expired")
        make_due(r)
        _, st, _, _ = r.shot("expired")
        check("ach=sign-in-again" in st and "refused=1" in r.settings(), "an expired token: 'sign in again', the token kept until a new sign-in (%s)" % st.split("ach=")[-1].split()[0])
        _, st, _, _ = r.shot("expired-home", screen="home")
        check("ach=sign-in-again" in st, "an expired token: Home says it too")

        run_keys(fresh)

        # ---- off = nothing sent --------------------------------------------------------------------------------------------------
        r, fake = fresh("off", enabled=False)
        for screen in ("sheet:achievements", "sheet:settings", "home", "sheet:achievements"):
            r.shot("off-" + screen.replace(":", "-"), screen=screen)
        check(fake.log() == [], "off: the page, Settings and Home sent nothing (%d requests)" % len(fake.log()))
        check(not os.path.exists(r.token_file()), "off: no token file")



def run_keys(fresh):
    if True:
        # ---- the keys: Tab, Enter, Paste ----------------------------------------------------------------------------------------
        r, fake = fresh("keys")
        _, st, _, _ = r.sign_in("keys", how="keys")
        check(os.path.isfile(r.token_file()) and "ach=signed-in" in st, "keys: user name, Tab, Paste, Enter signs in (%s)" % st.split("ach=")[-1].split()[0])


def run_pictures(fresh, scratch_root):
    if True:
        # ---- pictures --------------------------------------------------------------------------------------------------------------
        r, fake = fresh("pics")
        pics = os.path.join(scratch_root, "pictures")
        os.makedirs(pics, exist_ok=True)
        for lang in ("en", "de"):
            for theme in ("dark", "light"):
                for label, size, extra in (("wide", "1100x700", ()), ("narrow380", "380x800", ("--touch",)), ("landscape", "844x390", ("--touch",))):
                    for screen in ("sheet:achievements-signedout", "sheet:achievements-signedin300") + (("sheet:achievements-signedin-waiting", "sheet:achievements-failure", "sheet:achievements-again") if label == "wide" else ()):
                        r.env["SA_LANG"] = lang
                        name = "%s-%s-%s-%s" % (screen.split("-", 1)[1], label, theme, lang)
                        out, st, _, _ = r.shot(name, screen=screen, size=size, extra=extra, theme=theme)
                        if os.path.isfile(out):
                            shutil.copy(out, os.path.join(pics, name + ".png"))
        print("pictures: " + pics)



if __name__ == "__main__":
    sys.exit(main())
