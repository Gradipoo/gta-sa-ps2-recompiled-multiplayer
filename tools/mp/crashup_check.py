#!/usr/bin/env python3
"""crashup_check.py: crash upload end to end (src/game/sa_crashup.h, docs/PRIVACY.md) against a local mock endpoint.

    python3 tools/mp/crashup_check.py [REPO]

One hidden game at a time. A: SA_CRASH_TEST crashes it -> crashes/crash-*_signal/ with a netcode line. B: the next start
POSTs one scrubbed JSON report with the key, and crashes/upload/ is empty after. C+D: another crash, then a start with
SA_CRASH_UPLOAD=0 sends and queues nothing. E: a start with a wrong key is refused (401) and keeps the report queued.
The real endpoint is never called. Exit 0 when every check passes."""
import glob, http.server, json, os, re, sys, tempfile, threading, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import paths  # noqa: E402
paths.no_portmap()
REPO = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 and not sys.argv[1].startswith("--") else paths.repo()
paths.gamectl(REPO)
from gamectl import HiddenGame  # noqa: E402

KEY = "test-key-not-secret"
got = []


class Mock(http.server.BaseHTTPRequestHandler):
    def do_POST(self):
        body = self.rfile.read(int(self.headers.get("Content-Length", "0") or 0))
        ok = self.headers.get("Authorization") == "Bearer " + KEY
        got.append({"auth": ok, "ua": self.headers.get("User-Agent"), "body": body})
        self.send_response(200 if ok else 401)
        self.end_headers()
        self.wfile.write(b"{}")

    def log_message(self, *a):
        pass


srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Mock)
threading.Thread(target=srv.serve_forever, daemon=True).start()
URL = "http://127.0.0.1:%d/hook" % srv.server_address[1]

run = os.path.join(paths.runs(), time.strftime("%Y%m%d-%H%M%S") + "-crashup")
reports = os.path.join(run, "reports")
os.makedirs(reports)
fails = []


def check(ok, what):
    print(("ok   " if ok else "FAIL ") + what, flush=True)
    if not ok:
        fails.append(what)


def game(tag, env, crash):
    data = os.path.join(run, "data", tag)
    for sub in ("cache", "mc0", "mc1"):
        os.makedirs(os.path.join(data, sub))
    e = {"SA_REPORTS_DIR": reports, "SA_CRASH_UPLOAD_HIDDEN": "1", "SA_CRASH_UPLOAD_URL": URL}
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
            time.sleep(20)  # the upload starts 5 s after the start; 8 s timeout
            check(g.proc.poll() is None, "%s: the game is still running after the upload" % tag)
    finally:
        try:
            g.stop()
        except Exception:
            pass
        try:
            g.close()
        except Exception:
            pass


def bundles():
    return sorted(glob.glob(os.path.join(reports, "crashes", "crash-*")))


def queued():
    return sorted(glob.glob(os.path.join(reports, "crashes", "upload", "*.json")))


game("A", {"SA_CRASH_TEST": "15", "SA_CRASH_UPLOAD_KEY": KEY}, True)
b = bundles()
check(len(b) == 1, "A: one crash folder (%d)" % len(b))
txt = open(os.path.join(b[0], "crash.txt"), errors="replace").read() if b else ""
check("netcode: " in txt, "A: crash.txt has the netcode line")
check(not got, "A: nothing sent during the crashing run")

game("B", {"SA_CRASH_UPLOAD_KEY": KEY}, False)
check(len(got) == 1 and got[0]["auth"], "B: one POST with the key (%d)" % len(got))
check(not queued(), "B: crashes/upload/ empty after the upload")
if got:
    raw = got[0]["body"].decode("utf-8", "replace")
    try:
        j = json.loads(raw)
    except ValueError:
        j = {}
    check(j.get("type") == "gta_sa_crash", "B: JSON report type")
    for k in ("build", "os", "time_utc", "what", "stack", "netcode", "log_tail"):
        check(bool(j.get(k)), "B: field %s present: %r" % (k, str(j.get(k))[:90]))
    check(len(j.get("log_tail", "").splitlines()) <= 200, "B: log tail <= 200 lines (%d)" % len(j.get("log_tail", "").splitlines()))
    home = os.path.expanduser("~")
    user = os.path.basename(home)
    check(home not in raw, "B: no home folder in the report")
    check(not re.search(r"\b%s\b" % re.escape(user), raw), "B: no user name in the report")
    check(not re.search(r"(?<![\d.])(\d{1,3}\.){3}\d{1,3}(?![\d.])", raw), "B: no IPv4 address in the report")
    check(got[0]["ua"] == "GTASARecompiled-crash-report", "B: user agent")
    with open(os.path.join(run, "report.json"), "w") as fh:
        fh.write(raw)

n = len(got)
game("C", {"SA_CRASH_TEST": "15", "SA_CRASH_UPLOAD_KEY": KEY}, True)
check(len(bundles()) == 2, "C: second crash folder")
game("D", {"SA_CRASH_UPLOAD": "0", "SA_CRASH_UPLOAD_KEY": KEY}, False)
check(len(got) == n, "D: opt-out: nothing sent")
check(not queued(), "D: opt-out: nothing queued")
game("E", {"SA_CRASH_UPLOAD_KEY": "wrong"}, False)
check(len(got) == n + 1 and not got[-1]["auth"], "E: wrong key: one refused POST")
check(len(queued()) == 1, "E: refused report kept for the next start (%d)" % len(queued()))

srv.shutdown()
print("run:", run)
print("PASS" if not fails else "FAIL: %d" % len(fails))
sys.exit(1 if fails else 0)
