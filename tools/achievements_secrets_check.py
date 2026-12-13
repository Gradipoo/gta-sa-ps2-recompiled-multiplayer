#!/usr/bin/env python3
"""No RetroAchievements password or token in anything the project produces (docs/ACHIEVEMENTS.md "Token store", "Reports").

  1. A made-up data home (tests/report_panel/make_fixture.py) holds a planted token store, the shared settings and two log lines
     that LEAK the made-up token and password, as a bug would. tools/report.py, tools/bugreport.py and tools/setup_report.py make
     their reports from it; every file in every report (zips unpacked, names too) is searched for the planted values, and the
     planted store file must not be in any of them.
  2. A folder tree (what the sign-in checks wrote, or a hidden run's scratch data) is searched: the password nowhere at all, the
     token only in the token store's own file.

    python3 tools/achievements_secrets_check.py [TREE ...]     (also called by achievements_net_check.py)

The C++ report (what a phone makes, src/debug/bundle.cpp + scrub.cpp) shares the never-list and the scrub rule, which
tools/debug_bundle_check.py compares byte for byte with bugreport.py; tools/launcher_report_check.py carries the same planted
values when a launcher is built."""
import os
import shutil
import subprocess
import sys
import tempfile
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(ROOT, "tests", "report_panel"))
import make_fixture  # noqa: E402

TOKEN, PASSWORD, USERNAME = b"FAKE0TOKEN7c1d0e", b"fake-pass-9f3k-not-real", b"FakePlayer"
TOKEN_FILES = ("token.dat",)  # the only files that may hold a token


def check(ok, what, fails):
    print(("ok   " if ok else "FAIL ") + what, flush=True)
    if not ok:
        fails.append(what)


def scan_tree(root, allow_token_in=TOKEN_FILES, secrets=(PASSWORD,)):
    """[(path, what)] for every file under `root` with the password in it (or the token, outside the token store's file)."""
    bad = []
    for d, _, names in os.walk(root):
        for n in names:
            p = os.path.join(d, n)
            try:
                with open(p, "rb") as f:
                    data = f.read()
            except OSError:
                continue
            for s in secrets:
                if s in data:
                    bad.append((p, "password"))
            if TOKEN in data and n not in allow_token_in:
                bad.append((p, "token"))
    return bad


def zip_texts(path):
    out = {}
    with zipfile.ZipFile(path) as z:
        for n in z.namelist():
            out[n] = z.read(n)
    return out


def run_tool(args, env):
    r = subprocess.run([sys.executable, "-I"] + args, env=env, capture_output=True, text=True, timeout=300, cwd=ROOT)
    return r


def run(exe=None, scratch=None, trees=()):
    fails = []
    work = tempfile.mkdtemp(prefix="ach-secrets-")
    try:
        home = os.path.join(work, "home")
        fakehome = os.path.join(work, "fakehome")
        os.makedirs(fakehome)
        make_fixture.build(home)
        with open(os.path.join(home, "build.log"), "w", encoding="utf-8") as f:
            f.write("[1/9] compiling\nld: error: undefined symbol foo\ntoken=FAKE0TOKEN7c1d0e leaked into a build log\nFAILED: x\n")
        check(os.path.isfile(os.path.join(home, "achievements", "token.dat")), "planted: the token store file is in the fixture's data home", fails)
        env = dict(os.environ, HOME=fakehome, USER="fakeuser", LOGNAME="fakeuser", SA_HOME=home, SA_BUILD_DIR=home, TZ="UTC", SA_LANG="en",
                   PYTHONDONTWRITEBYTECODE="1", SA_UPDATE_CHECK="0")
        outs = {}
        r = run_tool(["tools/report.py", os.path.join(work, "report.zip"), "--json"], env)
        check(r.returncode == 0 and os.path.isfile(os.path.join(work, "report.zip")), "report.py makes a report" + ("" if r.returncode == 0 else ": " + r.stderr[-300:]), fails)
        if os.path.isfile(os.path.join(work, "report.zip")):
            outs["report.py"] = zip_texts(os.path.join(work, "report.zip"))
        r = run_tool(["tools/bugreport.py", "--dir", home, "--out", os.path.join(work, "bug.zip")], env)
        check(r.returncode == 0 and os.path.isfile(os.path.join(work, "bug.zip")), "bugreport.py makes a report" + ("" if r.returncode == 0 else ": " + r.stderr[-300:]), fails)
        if os.path.isfile(os.path.join(work, "bug.zip")):
            outs["bugreport.py"] = zip_texts(os.path.join(work, "bug.zip"))
        r = run_tool(["tools/setup_report.py", "--step", "test", "--code", "1", "--out", os.path.join(work, "setup-report.txt")], env)
        if os.path.isfile(os.path.join(work, "setup-report.txt")):
            with open(os.path.join(work, "setup-report.txt"), "rb") as f:
                outs["setup_report.py"] = {"setup-report.txt": f.read()}
        check("setup_report.py" in outs, "setup_report.py makes a report" + ("" if "setup_report.py" in outs else ": " + (r.stderr or r.stdout)[-300:]), fails)
        files = 0
        for tool, content in outs.items():
            files += len(content)
            leaks = [(n, w) for n, data in content.items() for w, v in (("token", TOKEN), ("password", PASSWORD), ("user", USERNAME)) if v in data or v in n.encode()]
            check(not leaks, "%s: no planted token, password or RetroAchievements name in any of its %d files %s" % (tool, len(content), leaks[:3]), fails)
            check(not any(n.split("/")[0] == "achievements" or n.endswith("token.dat") or "settings.ini" in n for n in content), "%s: the achievements folder is not in it" % tool, fails)
        check(files > 0, "searched %d files in the reports" % files, fails)
        # the made-up leak lines were scrubbed, not just left out with the whole log
        game = outs.get("report.py", {})
        logs = [d for n, d in game.items() if n.startswith("logs/game-20261124-135002")]
        check(bool(logs) and b"<secret removed>" in logs[0], "report.py: the leaked fields in the run log are replaced, the rest of the log stays", fails)
        # a Windows-style backup of the saves holds the memory card only
        for tree in ([scratch] if scratch else []) + list(trees):
            bad = scan_tree(tree)
            check(not bad, "%s: the password is nowhere in any file, the token only in token.dat %s" % (os.path.basename(tree.rstrip("/")) or tree, bad[:3]), fails)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    return len(fails)


if __name__ == "__main__":
    n = run(trees=sys.argv[1:])
    print("FAILED" if n else "all ok")
    sys.exit(1 if n else 0)
