#!/usr/bin/env python3
"""crashprompt_check.py: the crash prompt end to end (src/game/sa_crashup.h, docs/REPORTING.md). Nothing is sent anywhere.

    python3 tools/mp/crashprompt_check.py [REPO]

One hidden game at a time; hidden runs never show the question, they write what it did in the crash folder's .crash-prompt.
A: SA_CRASH_TEST crashes the game -> crashes/crash-*_signal/ with crash.txt (netcode line), and the prompt helper writes
   crash-log.txt (scrubbed) and ".crash-prompt: prompt skipped (hidden test run)".
B: the next start asks nothing again (no folder without its marker gets a second marker), and starts no prompt.
C: SA_CRASH_PROMPT=0: a crash writes the folder, but no crash-log.txt and no marker from the helper.
D: fallback: a crash folder left without a marker (the helper did not run) is handled at the next start.
E: while A runs, the game and its helper have no TCP connection to anywhere but this computer (lsof).
Exit 0 when every check passes."""
import glob, os, re, subprocess, sys, threading, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import paths  # noqa: E402
paths.no_portmap()
REPO = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 and not sys.argv[1].startswith("--") else paths.repo()
paths.gamectl(REPO)
from gamectl import HiddenGame  # noqa: E402

run = os.path.join(paths.runs(), time.strftime("%Y%m%d-%H%M%S") + "-crashprompt")
reports = os.path.join(run, "reports")
os.makedirs(reports)
fails = []
remote = []
watch = [False]


def check(ok, what):
    print(("ok   " if ok else "FAIL ") + what, flush=True)
    if not ok:
        fails.append(what)


def watcher():
    while watch[0]:
        try:
            out = subprocess.run(["lsof", "-nP", "-iTCP"], capture_output=True, text=True, timeout=10).stdout
        except Exception:
            out = ""
        for line in out.splitlines():
            if not re.match(r"^(sa|game)\b", line):
                continue
            m = re.search(r"->([^ ]+)", line)
            if m and not re.match(r"(127\.|\[::1\]|localhost)", m.group(1)):
                remote.append(line.strip())
        time.sleep(0.5)


def game(tag, env, crash):
    data = os.path.join(run, "data", tag)
    for sub in ("cache", "mc0", "mc1"):
        os.makedirs(os.path.join(data, sub))
    e = {"SA_REPORTS_DIR": reports}
    e.update(env)
    g = HiddenGame(paths.exe(REPO), paths.iso(REPO), data, paths.port(48470), env=e, keep=True,
                   work=os.path.join(run, tag), kept_note=None, timeout=60.0)
    try:
        g.wait(300)
        if crash:
            end = time.time() + 120
            while time.time() < end and g.proc.poll() is None:
                time.sleep(1)
            check(g.proc.poll() is not None, "%s: the game crashed (SA_CRASH_TEST), exit %s" % (tag, g.proc.poll()))
        else:
            time.sleep(15)
            check(g.proc.poll() is None, "%s: the game is still running" % tag)
    finally:
        for f in (g.stop, g.close):
            try:
                f()
            except Exception:
                pass
    time.sleep(4)  # the helper writes after the game is gone


def bundles():
    return sorted(d for d in glob.glob(os.path.join(reports, "crashes", "crash-*_signal")) if os.path.isdir(d))


def text(p):
    try:
        return open(p, errors="replace").read()
    except OSError:
        return None


watch[0] = True
threading.Thread(target=watcher, daemon=True).start()
game("A", {"SA_CRASH_TEST": "15"}, True)
watch[0] = False
b = bundles()
check(len(b) == 1, "A: one crash folder (%d)" % len(b))
d = b[0] if b else reports
ct = text(os.path.join(d, "crash.txt")) or ""
check("netcode: " in ct, "A: crash.txt has the netcode line")
cl = text(os.path.join(d, "crash-log.txt"))
check(cl is not None, "A: the helper wrote crash-log.txt")
mk = text(os.path.join(d, ".crash-prompt")) or ""
check("prompt skipped (hidden test run)" in mk, "A: marker: %r" % mk.strip())
if cl:
    home = os.path.expanduser("~")
    user = os.path.basename(home)
    check(home not in cl, "A: no home folder in crash-log.txt")
    check(not re.search(r"\b%s\b" % re.escape(user), cl), "A: no user name in crash-log.txt")
    check(not re.search(r"(?<![\d.])(\d{1,3}\.){3}\d{1,3}(?![\d.])", cl), "A: no IPv4 address in crash-log.txt")
    tail = cl.split("---- the run log's last 200 lines ----\n", 1)
    check(len(tail) == 2 and len(tail[1].splitlines()) <= 201, "A: crash-log.txt has the log's last 200 lines")
check(not remote, "E: no connection from the game or helper to outside this computer (%d)" % len(remote))
for line in remote[:5]:
    print("    " + line)

game("B", {}, False)
mk2 = text(os.path.join(d, ".crash-prompt")) or ""
check(mk2 == mk, "B: next start: the crash is not asked about again")

# D: pretend the helper did not run for A's crash
try:
    os.remove(os.path.join(d, ".crash-prompt"))
    os.remove(os.path.join(d, "crash-log.txt"))
except OSError:
    pass
game("D", {}, False)
mk3 = text(os.path.join(d, ".crash-prompt")) or ""
check("prompt skipped (hidden test run)" in mk3 and os.path.exists(os.path.join(d, "crash-log.txt")),
      "D: fallback at the next start handled the crash (%r)" % mk3.strip())

game("C", {"SA_CRASH_TEST": "15", "SA_CRASH_PROMPT": "0"}, True)
nb = [x for x in bundles() if x != d]
check(len(nb) == 1, "C: second crash folder")
if nb:
    time.sleep(2)
    check(not os.path.exists(os.path.join(nb[0], ".crash-prompt")), "C: prompt off: no marker")
    check(not os.path.exists(os.path.join(nb[0], "crash-log.txt")), "C: prompt off: helper did nothing")
game("C2", {"SA_CRASH_PROMPT": "0"}, False)
if nb:
    check(not os.path.exists(os.path.join(nb[0], ".crash-prompt")), "C: prompt off: next start does nothing either")

print("run:", run)
print("PASS" if not fails else "FAIL: %d" % len(fails))
sys.exit(1 if fails else 0)
