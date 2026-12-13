#!/usr/bin/env python3
"""Two hidden game runs against the fake RetroAchievements server (docs/ACHIEVEMENTS.md "Tests"): made-up user, token and set, a
local server on 127.0.0.1 (SA_ACHIEVEMENTS_SERVER), no account, nothing leaves the machine. PS2X_HIDDEN=1 PS2X_AUDIO_SIM=1.

    python3 tools/achievements_game_check.py --exe build/sa --iso DISC.iso [--keep]

  run 1 (setting on, a made-up token in the scratch token store): the game signs in by the token, hashes its own executable, loads the
        made-up set by the disc's hash, one achievement unlocks (a poke makes its condition true) and is sent to the server;
        the game log and every file in the scratch folder are searched for the token (outside token.dat) and the password.
  run 2 (setting OFF, the same token store): not one request reaches the server.
The fake server's token store is written here in the file format of src/game/sa_achievements_store.cpp (plain file kind, "P" + RA1
text): the game has no sign-in over its control channel on purpose (a password never travels it), the sign-in itself is checked by
tools/achievements_net_check.py."""
import argparse
import json
import os
import re
import sys
import tempfile
import time
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "tests", "achievements"))
import gamectl  # noqa: E402
import achievements_net_check as net  # noqa: E402
import achievements_secrets_check as sec  # noqa: E402

FAILS = []


def check(ok, what):
    print(("ok   " if ok else "FAIL ") + what, flush=True)
    if not ok:
        FAILS.append(what)


def game_fields(reply):
    out = {}
    for k, v in re.findall(r"(\w+)=(\"[^\"]*\"|\[[^\]]*\]|[^ ]*)", reply):
        out.setdefault(k, v)  # the first one: the game's own `unlocked=[ids]`, not the session's count after it
    return out


def server_log(port):
    with urllib.request.urlopen("http://127.0.0.1:%d/__log" % port, timeout=10) as r:
        return json.load(r)


def seed(work, enabled):
    d = os.path.join(work, "achievements")
    os.makedirs(d, mode=0o700, exist_ok=True)
    fd = os.open(os.path.join(d, "token.dat"), os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w") as f:
        f.write("PRA1\n%s\n%s\n" % (net.USER, net.TOKEN))
    with open(os.path.join(d, "settings.ini"), "w") as f:
        f.write("enabled=%d\nrefused=0\nuser=%s\n" % (1 if enabled else 0, net.USER))


def run(exe, iso, srv, enabled, keep, boot, port):
    work = tempfile.mkdtemp(prefix="achgame_")
    data = os.path.join(work, "data")
    os.makedirs(os.path.join(data, "mc0"))
    os.makedirs(os.path.join(data, "mc1"))
    os.makedirs(os.path.join(data, "cache"))
    seed(work, enabled)
    env = {"SA_ACHIEVEMENTS_SERVER": "http://127.0.0.1:%d" % srv.port, "PS2X_HIDDEN_WINDOW": "1280x720"}
    info = {}
    with gamectl.HiddenGame(exe, iso, data, port, env=env, keep=keep, timeout=boot, copy_data=False, work=work, unset=("SA_HOME", "SA_ACHIEVEMENTS")) as g:
        if not g.wait(boot):
            sys.exit("game did not answer")
        t0 = time.time()
        f = {}
        want = "signed-in" if enabled else "off"
        while time.time() - t0 < 240:
            f = game_fields(g.send("ach", 60.0))
            if enabled and "state=signed-in" in g.send("ach", 60.0) and "achievements=2" in g.send("ach", 60.0):
                break
            if not enabled and time.time() - t0 > 40:
                break
            time.sleep(1.0)
        reply = g.send("ach", 60.0)
        print("  ach:", reply[:300])
        info["reply"] = reply
        if enabled:
            check("state=signed-in" in reply and "user=\"FakePlayer\"" in reply, "run 1: signed in by the token as FakePlayer")
            check("hash_ok=1" in reply, "run 1: the executable's hash matches the known disc")
            check("achievements=2" in reply, "run 1: the made-up set is loaded (2 achievements)")
            for _ in range(20):  # the condition becomes true after a frame it was false in
                time.sleep(0.5)
                g.send("poke 0x66b7b0 05", 30.0)
                if "9001" in game_fields(g.send("ach", 60.0)).get("unlocked", ""):
                    break
            time.sleep(2.0)
            log = server_log(srv.port)
            apis = [e["api"] for e in log]
            print("  server saw:", apis)
            check("9001" in game_fields(g.send("ach", 60.0)).get("unlocked", ""), "run 1: the achievement unlocked in the game")
            check(any(e["api"] == "awardachievement" and str(e.get("a")) == "9001" for e in log), "run 1: the unlock reached the server")
            check("login2" in apis and "achievementsets" in apis and "startsession" in apis, "run 1: sign-in by token, game id and set requested")
            check(all("fake" not in (e.get("ua") or "") for e in log) and all((e.get("ua") or "").startswith("GTASARecompiled/") for e in log if e["api"] != "badge"),
                  "run 1: every request carries the User-Agent GTASARecompiled/<version> (...)")
        else:
            time.sleep(8.0)
            check("enabled=0" in reply or "state=off" in reply, "run 2: the game says the setting is off")
            check(server_log(srv.port) == [], "run 2: setting off, a token stored: not one request reached the server")
        with open(os.path.join(work, "game.log"), errors="replace") as fh:
            game_log = fh.read()
        bad = sec.scan_tree(work)
    check(net.TOKEN not in game_log and net.PASSWORD not in game_log, "run %d: no token or password in the game log" % (1 if enabled else 2))
    check(not bad, "run %d: the password nowhere in the scratch folder, the token only in token.dat %s" % (1 if enabled else 2, bad[:3]))
    return info


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--exe", required=True)
    ap.add_argument("--iso", required=True)
    ap.add_argument("--port", type=int, default=47643)
    ap.add_argument("--keep", action="store_true")
    ap.add_argument("--boot-timeout", type=float, default=900.0)
    ap.add_argument("--only", choices=("on", "off"))
    a = ap.parse_args()
    for enabled in ((True, False) if not a.only else (a.only == "on",)):
        with net.Server() as srv:
            print("run: setting %s, fake server on port %d" % ("ON" if enabled else "OFF", srv.port), flush=True)
            run(a.exe, a.iso, srv, enabled, a.keep, a.boot_timeout, a.port)
    print("FAILED" if FAILS else "all ok")
    sys.exit(1 if FAILS else 0)


if __name__ == "__main__":
    main()
