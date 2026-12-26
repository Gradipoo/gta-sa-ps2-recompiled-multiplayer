#!/usr/bin/env python3
"""CJ Trash Talk in two hidden games on this computer (a host with the mod on, a joiner without it), in Pershing Square (busy streets).

    python3 -I tools/trashtalk_live.py [--exe build/sa] [--iso DISC] [--data DIR] [--keep]

The host gets a copy of examples/mods/trash-talk with Enabled on and a 20 s fight; the joiner has no mod. Both start a new
game, the host hosts, the joiner joins on this computer, both stand in Pershing Square 3 m apart. Then: taunts back and forth
(`trashtalk taunt`) until the fight, the fight's crowd, the end, and the host switching it off. Each step prints one line;
screenshots of both games go to the scratch folder (kept with --keep). Needs your disc and a build. Exits non-zero on a failure.
Your data folder is only read (copied without saves, mods, recordings)."""
import argparse
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402
import netview  # noqa: E402
import sa_paths  # noqa: E402

# Pershing Square: busy (a full street of people) and away from Grove Street, whose arrival cutscene the opening mission still
# waits for: teleporting a new game's CJ straight into Grove Street breaks that mission's script and freezes the game
SPOT = (1479.0, -1672.0, 14.1)
SKIP = gamectl.SKIP_DATA + ("mc0*", "mc1*", "coop*", "*.sav")


def field(reply, name):
    m = re.search(r"\b%s=([^ |]+)" % name, reply)
    return m.group(1) if m else None


def brawls(reply):
    return [dict(re.findall(r"(\w+)=([^ ]+)", part)) for part in reply.split(" | ")[1:]]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--exe", default=os.path.join(sa_paths.ROOT, "build", "sa"))
    ap.add_argument("--iso", default=os.environ.get("SA_ISO", ""))
    ap.add_argument("--data", default=os.path.expanduser("~/Library/Application Support/GTASARecomp/SA"))
    ap.add_argument("--keep", action="store_true")
    ap.add_argument("--shots", help="a folder: screenshots of both games at every step (taunts, fight, crowd, end) go there")
    a = ap.parse_args()
    failures = []

    shot_n = [0]

    def shots(label):
        if not a.shots:
            return
        os.makedirs(a.shots, exist_ok=True)
        shot_n[0] += 1
        for g, name in ((host, "host"), (join, "join")):
            g.send("screenshot " + os.path.join(os.path.abspath(a.shots), "%02d_%s_%s.png" % (shot_n[0], label, name)), 120)

    def check(ok, what):
        print(("ok    " if ok else "FAIL  ") + what, flush=True)
        if not ok:
            failures.append(what)

    import tempfile
    import shutil
    mods = tempfile.mkdtemp(prefix="trashtalk_mod_")
    mod = os.path.join(mods, "trash-talk")
    shutil.copytree(os.path.join(sa_paths.ROOT, "examples", "mods", "trash-talk"), mod)
    with open(os.path.join(mod, "settings.ini"), "w") as fh:
        fh.write("enabled=1\nfight_seconds=20\n")
    host = gamectl.HiddenGame(a.exe, a.iso, a.data, 47101, mods=[mod], keep=a.keep, skip=SKIP, prefix="trashtalk_host_")
    join = gamectl.HiddenGame(a.exe, a.iso, a.data, 47102, keep=a.keep, skip=SKIP, prefix="trashtalk_join_")
    try:
        for g in (host, join):
            if not g.wait(600):
                sys.exit("a game did not answer")
            check(g.wait_player(400), "new game, the player is there")
            for _ in range(10):  # the opening cutscene
                g.send("press Shift 150")
                time.sleep(1.5)
            time.sleep(4)
        x, y, z = SPOT
        host.send("trainer tp %.1f %.1f %.1f 0" % (x, y, z))
        join.send("trainer tp %.1f %.1f %.1f 0" % (x + 3.0, y, z))
        time.sleep(4)
        check(host.send("net host 7788 " + netview.CODE).startswith("ok"), "host")
        check(join.send("net join 127.0.0.1:7788 " + netview.CODE).startswith("ok"), "join on this computer")
        t0 = time.time()
        while time.time() - t0 < 60 and field(netview.status(join), "me") in (None, "-1"):
            time.sleep(1)
        check(field(netview.status(join), "me") == "1", "joined as player 1")
        time.sleep(8)  # the puppets appear, the settings are read
        hs = host.send("trashtalk")
        check(field(hs, "mine") == "1" and field(hs, "session") == "1", "host: the mod's Enabled setting is read and on: " + hs[:120])
        t0 = time.time()
        while time.time() - t0 < 10 and field(join.send("trashtalk"), "session") != "1":
            time.sleep(0.5)
        js = join.send("trashtalk")
        check(field(js, "mine") == "0" and field(js, "session") == "1", "joiner without the mod follows the host's switch")
        # back and forth: heat 1, 2, 3, 4 -> fight
        for i, (g, target) in enumerate([(join, 0), (host, 1), (join, 0), (host, 1)]):
            g.send("trashtalk taunt %d" % target)
            time.sleep(1.6)
            b = brawls(host.send("trashtalk"))
            check(bool(b) and b[0].get("heat") == str(i + 1), "taunt %d: heat %s" % (i + 1, b[0].get("heat") if b else "-"))
            shots("taunt%d" % (i + 1))
        time.sleep(2)
        hb, jb = brawls(host.send("trashtalk")), brawls(join.send("trashtalk"))
        check(bool(hb) and hb[0].get("phase") == "2", "host: the fight started")
        check(bool(jb) and jb[0].get("phase") == "2" and jb[0].get("members") == hb[0].get("members"), "joiner sees the same fight")
        shots("fight_start")
        for t in range(3):  # the crowd gathers
            time.sleep(2)
            shots("crowd%d" % (t + 1))
        hs, js = host.send("trashtalk"), join.send("trashtalk")
        print("      host  " + hs[:260], flush=True)
        print("      join  " + js[:260], flush=True)
        check(int(field(hs, "managed") or 0) + int(field(js, "managed") or 0) > 0, "bystanders took part")
        for g, name in ((host, "host"), (join, "join")):
            g.send("screenshot " + os.path.join(g.work, "fight_%s.png" % name), 120)
        print("      networld host: " + host.send("networld", 60)[:200], flush=True)
        # the end: 20 s fight
        t0 = time.time()
        while time.time() - t0 < 40:
            b = brawls(host.send("trashtalk"))
            if b and b[0].get("phase") == "3":
                break
            if a.shots and int(time.time() - t0) % 5 == 0:
                shots("fighting")
            time.sleep(1)
        shots("result")
        time.sleep(2)
        shots("after")
        b = brawls(host.send("trashtalk"))
        check(bool(b) and b[0].get("phase") == "3", "the fight ended: " + (str(b[0]) if b else "-"))
        # switching it off on the host
        host.send("trashtalk force off")
        time.sleep(4)
        js = join.send("trashtalk")
        check(field(js, "session") == "0" and field(js, "managed") == "0", "host off: the joiner lets go too (%s)" % js[:160])
        for g in (host, join):
            check(g.proc.poll() is None and g.send("ping").startswith("ok"), "still running")
        if a.keep:
            print("screenshots: %s, %s" % (host.work, join.work))
    finally:
        join.close()
        host.close()
        shutil.rmtree(mods, ignore_errors=True)
    print("trashtalk live: " + ("FAILED (%d)" % len(failures) if failures else "ok"), flush=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
