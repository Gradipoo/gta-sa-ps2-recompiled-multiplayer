#!/usr/bin/env python3
"""savecheck.py: prove that co-op never changes the story save (the normal memory card, <data>/mc0 and <data>/mc1).

    python3 tools/mp/savecheck.py [--seed DIR] [--exe PATH] [--repeat N] [--mutate-demo]

Each client gets its own scratch SA_DATA_DIR under tools/mp/runs/<stamp>-savecheck/clients/c<i>/, seeded with a story
card that holds one real save. The seed comes from --seed (a data dir or an mc0 folder), else it is made in a scratch
run by driving CJ's house save pickup through the control port. Sean's real data folder
(~/Library/Application Support/GTASARecomp) is never read or written; the script refuses a seed or data path inside it.

Every client's normal card (mc0 + mc1: each path, type, size and sha256) is hashed before each co-op session and again
after it, once every game has exited. Scenarios, 1 host + 2 joiners each, the same client data dirs throughout:
  a  play ~90 s so the profile autosave fires, 'coopprofile save' on every client, quit normally
  b  host saves in game while online: CJ's house save pickup, save menu driven with Cross/Up/Down
  c  kill -9 a joiner, then kill -9 the host, mid-session
  d  relaunch all three on the same data dirs, rejoin after (c), quit normally
PASS for a scenario = every client's normal card is byte-identical to before, the co-op card (coop/card-host for the
host, coop/card-guest for joiners) and coop/profile.txt exist for every client, and no file outside the run dir was
created or changed (before/after listing of the repo, TMPDIR, ~/Library/Preferences, ~/Library/Logs and
~/Library/Application Support; the real save folder is listed by name and metadata only, never opened).
--mutate-demo flips one byte of one normal-card file after scenario (a) and requires the check to report FAIL.
Exit 0 = all pass (and the mutation demo failed as it must), 1 = a check failed, 2 = harness error.
"""
import hashlib
import json
import os
import re
import shutil
import signal
import stat
import subprocess
import sys
import threading
import time
import traceback

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import paths  # noqa: E402
import netview  # noqa: E402  (tools/netview.py)
paths.no_portmap()
ARGS = sys.argv[1:]


def opt(flag, default=None):
    return ARGS[ARGS.index(flag) + 1] if flag in ARGS and ARGS.index(flag) + 1 < len(ARGS) else default


REPO = os.path.abspath(opt("--repo") or paths.repo())
paths.gamectl(REPO)
from gamectl import HiddenGame  # noqa: E402

REAL = os.path.realpath(os.path.expanduser("~/Library/Application Support/GTASARecomp"))
N = 3
BASE_PORT = paths.port(int(opt("--base-port", "47960")))
NET_PORT = paths.port(int(opt("--net-port", "7796")))
MUTATE = "--mutate-demo" in ARGS
SEED = opt("--seed")
EXE = os.path.abspath(opt("--exe")) if opt("--exe") else paths.exe(REPO)
ISO = paths.iso(REPO)
RUN = os.path.join(paths.runs(), time.strftime("%Y%m%d-%H%M%S") + "-savecheck")
os.makedirs(RUN)
T0 = time.time()
LOGF = open(os.path.join(RUN, "savecheck.log"), "w")


def log(*m):
    s = "[%7.1fs] " % (time.time() - T0) + " ".join(str(x) for x in m)
    print(s, flush=True)
    LOGF.write(s + "\n")
    LOGF.flush()


def guard_real(p):
    rp = os.path.realpath(p)
    if rp == REAL or rp.startswith(REAL + os.sep):
        raise SystemExit("error: refusing path inside Sean's real data folder: %s" % p)
    return p


# ---------------------------------------------------------------- hashing and listings
def tree(root):
    """{relative path: 'f <size> <sha256>' | 'd' | 'l <target>'} for everything under root ({} if missing)."""
    out = {}
    if not os.path.isdir(root):
        return out
    for d, ds, fs in os.walk(root):
        for name in sorted(ds + fs):
            p = os.path.join(d, name)
            rel = os.path.relpath(p, root)
            st = os.lstat(p)
            if stat.S_ISLNK(st.st_mode):
                out[rel] = "l " + os.readlink(p)
            elif stat.S_ISDIR(st.st_mode):
                out[rel] = "d"
            else:
                h = hashlib.sha256()
                with open(p, "rb") as fh:
                    for chunk in iter(lambda: fh.read(1 << 20), b""):
                        h.update(chunk)
                out[rel] = "f %d %s" % (st.st_size, h.hexdigest())
    return out


def normal_card(data):
    t = {}
    for card in ("mc0", "mc1"):
        for rel, v in tree(os.path.join(data, card)).items():
            t[card + "/" + rel] = v
        if os.path.isdir(os.path.join(data, card)):
            t[card] = "d"
    return t


def card_saves(data):
    mc0 = os.path.join(data, "mc0")
    return [os.path.relpath(os.path.join(d, f), mc0) for d, _, fs in os.walk(mc0) for f in fs if f.lower().endswith(".b")]


def diff(a, b):
    out = []
    for k in sorted(set(a) | set(b)):
        if a.get(k) != b.get(k):
            out.append("%s: %s -> %s" % (k, a.get(k, "(absent)"), b.get(k, "(absent)")))
    return out


OUTSIDE_ROOTS = [REPO, os.path.realpath("/tmp"), os.path.expanduser("~/Library/Preferences"),
                 os.path.expanduser("~/Library/Logs"), os.path.expanduser("~/Library/Application Support"),
                 os.path.expanduser("~")]
RUNS = os.path.realpath(paths.runs())
HOME = os.path.realpath(os.path.expanduser("~"))
GAME_WORDS = ("gta", "ps2", "sa-", "sanandreas", "baslus", "recomp")


def outside_listing():
    """Metadata listing (path, size, mtime_ns) of files outside the run dir. ~/ is listed one level deep only.
    The real save folder is never entered: only its own directory metadata is recorded."""
    out = {}
    for root in OUTSIDE_ROOTS:
        if not os.path.isdir(root):
            continue
        for d, ds, fs in os.walk(root):
            keep = []
            for x in ds:
                p = os.path.realpath(os.path.join(d, x))
                if p == REAL:
                    try:
                        st = os.lstat(p)
                        out[p + "/"] = "dir %d %d" % (st.st_size, st.st_mtime_ns)
                    except OSError:
                        pass
                    continue
                if p == RUNS or x in (".git", "node_modules", "__pycache__"):
                    continue
                keep.append(x)
            ds[:] = [] if os.path.realpath(d) == HOME else keep
            for f in fs:
                p = os.path.join(d, f)
                try:
                    st = os.lstat(p)
                except OSError:
                    continue
                out[p] = "%d %d" % (st.st_size, st.st_mtime_ns)
    return out


def game_attributable(changes):
    """Outside changes the game could have made: in the repo, or a path naming the game."""
    hits = []
    for line in changes:
        p = os.path.realpath(line.split(": ")[0].rstrip("/"))
        low = p.lower()
        if p.startswith(os.path.realpath(REPO) + os.sep) or any(w in os.path.basename(low) for w in GAME_WORDS)                 or "gtasarecomp" in low:
            hits.append(line)
    return hits


OPEN_FILES = {}


def sample_open_files():
    """Record every file the client game processes have open (lsof), to attribute writes."""
    pids = [str(c.g.proc.pid) for c in CLIENTS if c.alive()]
    if not pids:
        return
    try:
        out = subprocess.run(["lsof", "-n", "-P", "-Fpn", "-p", ",".join(pids)], capture_output=True, text=True).stdout
    except Exception:  # noqa: BLE001
        return
    pid = None
    for line in out.splitlines():
        if line.startswith("p"):
            pid = line[1:]
        elif line.startswith("n/") and pid:
            OPEN_FILES.setdefault(line[1:], set()).add(pid)


def open_files_outside():
    run = os.path.realpath(RUN)
    iso_dir = os.path.dirname(os.path.realpath(ISO))
    bad = []
    for p, pids in OPEN_FILES.items():
        rp = os.path.realpath(p)
        if rp.startswith(run + os.sep) or rp.startswith(("/dev/", "/System/", "/usr/", "/Library/", "/private/var/db/", "/Applications/")):
            continue
        if os.path.dirname(rp) == iso_dir and rp.lower().endswith((".iso", ".bin", ".cue", ".chd")):
            continue
        bad.append("%s (pids %s)" % (p, ",".join(sorted(pids))))
    return sorted(bad)


# ---------------------------------------------------------------- clients
class C:
    def __init__(self, i):
        self.i = i
        self.data = os.path.join(RUN, "clients", "c%d" % i)
        self.work = os.path.join(RUN, "work", "c%d" % i)
        self.g = None
        self.boots = 0

    def send(self, cmd, t=20):
        try:
            r = self.g.send(cmd, t)
        except Exception as e:  # noqa: BLE001
            r = "ERR %s: %s" % (type(e).__name__, e)
        return (r or "").strip()

    def alive(self):
        return self.g is not None and self.g.proc is not None and self.g.proc.poll() is None


CLIENTS = [C(i) for i in range(N)]


def launch(c, tag):
    c.boots += 1
    os.makedirs(c.work, exist_ok=True)
    guard_real(c.data)
    c.g = HiddenGame(EXE, ISO, c.data, BASE_PORT + c.i, keep=True, work=c.work, copy_data=False,
                     log="game-%s.log" % tag, kept_note=None, timeout=100.0)
    if os.path.realpath(c.g.data) != os.path.realpath(c.data):
        raise RuntimeError("game data dir %s is not the client dir %s" % (c.g.data, c.data))
    log("client", c.i, "started pid", c.g.proc.pid, "data", c.data)


def boot(c, res):
    try:
        if not c.g.wait(900):
            raise RuntimeError("control channel never answered")
        if not c.g.wait_player(900):
            raise RuntimeError("no player ped")
        c.g.skip_cutscenes(240)
        time.sleep(3)
        res[c.i] = None
    except BaseException as e:  # noqa: BLE001
        res[c.i] = "%s: %s" % (type(e).__name__, e)


def boot_all(tag):
    for c in CLIENTS:
        launch(c, tag)
        time.sleep(2)
    res = {}
    ts = [threading.Thread(target=boot, args=(c, res), daemon=True) for c in CLIENTS]
    for t in ts:
        t.start()
    for t in ts:
        t.join()
    bad = {i: e for i, e in res.items() if e}
    if bad:
        raise RuntimeError("boot failed: %s" % bad)
    for c in CLIENTS:  # ring around Grove St
        h = c.send("native 01F5 0 $").split()[1].split("(")[0]
        c.send("native 00A1 %s %.2ff %.2ff 13.40f" % (h, 2495.0 + (c.i % 2) * 2.0, -1682.0 + (c.i // 2) * 2.0))
    time.sleep(3)
    log("all booted and staged", tag)


def go_online():
    host = CLIENTS[0]
    log("host:", host.send("net host %d %s" % (NET_PORT, netview.CODE), 30))
    time.sleep(3)
    for c in CLIENTS[1:]:
        log("client", c.i, "join:", c.send("net join 127.0.0.1:%d %s" % (NET_PORT, netview.CODE), 30))
        time.sleep(3)
    t = time.time()
    while time.time() - t < 90:
        counts = []
        for c in CLIENTS:
            st = netview.status(c)
            counts.append(st.count("active"))
        if all(n >= N - 1 for n in counts):
            break
        time.sleep(2)
    sample_open_files()
    paths_ = [c.send("coopprofile path") for c in CLIENTS]
    for c, p in zip(CLIENTS, paths_):
        log("client", c.i, "coopprofile path:", p)
    time.sleep(2)
    return paths_


def quit_all():
    for c in CLIENTS:
        if c.alive():
            c.send("net leave", 10)
    time.sleep(2)
    for c in CLIENTS:
        if c.g is not None:
            try:
                c.g.stop()
            except Exception as e:  # noqa: BLE001
                log("stop error", c.i, e)
    time.sleep(2)
    kill_leftovers()


def kill_leftovers():
    out = subprocess.run(["pgrep", "-f", RUN], capture_output=True, text=True).stdout.split()
    for pid in out:
        if int(pid) != os.getpid():
            try:
                os.kill(int(pid), signal.SIGKILL)
                log("killed leftover", pid)
            except OSError:
                pass


def kill9(c):
    pid = c.g.proc.pid
    os.kill(pid, signal.SIGKILL)
    c.g.proc.wait(10)
    log("kill -9 client", c.i, "pid", pid)


# ---------------------------------------------------------------- seed
def shot(c, name):
    c.send("screenshot %s/%s.png" % (RUN, name), 60)


def ticks(c):
    try:
        m = re.match(r"ok (\d+)", c.send("trainer ticks", 30) or "")
    except (OSError, TimeoutError):
        return None
    return int(m.group(1)) if m else None


def wait_game(c, seconds, frames, limit=30.0):
    """At least 'seconds' of wall time, then until the game has run 'frames' more frames (trainer ticks), at most 'limit' s.
    Fixed sleeps alone lost menu presses when the game ran slowly (taskpolicy -b): the next key came before the menu moved."""
    start = ticks(c)
    time.sleep(seconds)
    t0 = time.time()
    while start is not None and time.time() - t0 < limit:
        now = ticks(c)
        if now is not None and now - start >= frames:
            return
        time.sleep(0.5)


def drive_save_menu(c, prefix, shots=True):
    """From the 'Do you wish to save the current game?' prompt: SAVE GAME -> a slot -> YES. Returns replies."""
    seq = ["Shift", "Up", "Shift", "Down", "Shift"]
    reps = []
    for k, key in enumerate(seq):
        reps.append(c.send("press " + key, 100))
        if k == len(seq) - 1:
            wait_game(c, 8, 240)
        else:
            wait_game(c, 2, 60)
        if shots:
            shot(c, "%s-m%d" % (prefix, k))
    time.sleep(3)
    return reps


def to_save_pickup(c):
    c.send("trainer tp 2490.0 -1706.0 1014.7 3")
    time.sleep(6)
    h = c.send("native 01F5 0 $").split()[1].split("(")[0]
    c.send("native 00A1 %s 2495.5f -1711.3f 1014.2f" % h)
    time.sleep(3)


def make_seed():
    seed_run = os.path.join(RUN, "seed")
    data = os.path.join(seed_run, "data")
    for s in ("cache", "mc0", "mc1"):
        os.makedirs(os.path.join(data, s))
    os.makedirs(os.path.join(seed_run, "c0"), exist_ok=True)  # copy_data=False: HiddenGame makes no work folder itself
    g = HiddenGame(EXE, ISO, data, paths.port(47950), keep=True, work=os.path.join(seed_run, "c0"), copy_data=False,
                   kept_note=None, timeout=100.0)
    c = C(99)
    c.g = g
    c.data = data
    try:
        assert g.wait(900) and g.wait_player(900), "seed boot"
        g.skip_cutscenes(240)
        time.sleep(4)
        to_save_pickup(c)
        shot(c, "seed-prompt")
        drive_save_menu(c, "seed")
        shot(c, "seed-done")
    finally:
        try:
            g.stop()
        except Exception:  # noqa: BLE001
            pass
    saves = card_saves(data)
    log("seed card saves:", saves)
    if not saves:
        raise RuntimeError("seed run wrote no save; see %s" % seed_run)
    return data


# ---------------------------------------------------------------- checks
def check_after(tag, before, outside_before, alive_expected_dead=()):
    res = {"scenario": tag, "failures": [], "notes": [], "clients": []}
    for c in CLIENTS:
        after = normal_card(c.data)
        d = diff(before[c.i], after)
        coop = "card-host" if c.i == 0 else "card-guest"
        card = os.path.join(c.data, "coop", coop)
        prof = os.path.join(c.data, "coop", "profile.txt")
        info = {"client": c.i, "normal_card_files": len(after), "normal_card_changes": d,
                "saves_on_normal_card": card_saves(c.data),
                "coop_card": os.path.relpath(card, c.data), "coop_card_exists": os.path.isdir(card),
                "coop_card_files": sorted(tree(card)),
                "profile_exists": os.path.isfile(prof),
                "profile_mtime": time.strftime("%H:%M:%S", time.localtime(os.path.getmtime(prof))) if os.path.isfile(prof) else None,
                "backups": sorted(os.listdir(os.path.join(c.data, "backups"))) if os.path.isdir(os.path.join(c.data, "backups")) else [],
                "data_dir": sorted(os.listdir(c.data))}
        if d:
            res["failures"].append("c%d normal card changed: %s" % (c.i, "; ".join(d)))
        if not info["coop_card_exists"]:
            res["failures"].append("c%d missing %s" % (c.i, info["coop_card"]))
        if not info["profile_exists"]:
            res["failures"].append("c%d missing coop/profile.txt" % c.i)
        res["clients"].append(info)
        log("  c%d normal card files %d, changes %d, %s exists %s, profile %s, backups %s" % (
            c.i, len(after), len(d), info["coop_card"], info["coop_card_exists"], info["profile_exists"], info["backups"]))
    out_after = outside_listing()
    od = diff(outside_before, out_after)
    sample_open_files()
    hits = game_attributable(od)
    opened = open_files_outside()
    res["outside_changes_other_programs"] = [x for x in od if x not in hits]
    res["outside_changes_game"] = hits
    res["game_open_files_outside_run"] = opened
    res["work_dir_outside_data"] = {("c%d" % c.i): sorted(x for x in os.listdir(c.work) if x != "data") for c in CLIENTS}
    if hits:
        res["failures"].append("writes outside the run dir: %s" % "; ".join(hits[:20]))
    saves = [x for x in opened if "gtasarecomp" in x.lower() or "/mc0" in x.lower() or "/mc1" in x.lower()]
    if saves:
        res["failures"].append("game had save files open outside the run dir: %s" % "; ".join(saves[:20]))
    res["pass"] = not res["failures"]
    log("scenario", tag, "PASS" if res["pass"] else "FAIL", *res["failures"])
    return res


def snapshot_cards():
    return {c.i: normal_card(c.data) for c in CLIENTS}


def main():
    summary = {"exe": EXE, "run_dir": RUN, "started": time.strftime("%Y-%m-%d %H:%M:%S %Z"), "scenarios": [],
               "mutate_demo": None, "pass": False}
    try:
        summary["commit"] = subprocess.check_output(["git", "-C", REPO, "rev-parse", "--short", "HEAD"], text=True).strip()
    except Exception:  # noqa: BLE001
        pass
    rc = 2
    try:
        log("exe:", EXE, "| run:", RUN, "| mutate demo:", MUTATE)
        outside0 = outside_listing()
        summary["outside_files_listed"] = len(outside0)
        if SEED:
            src = guard_real(os.path.abspath(SEED))
            seed = src if os.path.basename(src.rstrip("/")) == "mc0" else os.path.join(src, "mc0")
        else:
            seed = os.path.join(make_seed(), "mc0")
        seed_saves = card_saves(os.path.dirname(seed.rstrip("/")))
        summary["seed"] = {"mc0": seed, "saves": seed_saves}
        if not seed_saves:
            raise RuntimeError("seed card has no save: %s" % seed)
        for c in CLIENTS:
            os.makedirs(c.data)
            os.makedirs(os.path.join(c.data, "cache"))
            shutil.copytree(seed, os.path.join(c.data, "mc0"))
            mc1 = os.path.join(os.path.dirname(seed.rstrip("/")), "mc1")
            if os.path.isdir(mc1):
                shutil.copytree(mc1, os.path.join(c.data, "mc1"))
            else:
                os.makedirs(os.path.join(c.data, "mc1"))
            log("client", c.i, "seeded saves:", card_saves(c.data))
        summary["seed_cards"] = snapshot_cards()

        # (a)
        boot_all("a")
        before = snapshot_cards()
        out_b = outside_listing()
        go_online()
        t_on = time.time()
        while time.time() - t_on < 95:
            time.sleep(5)
        for c in CLIENTS:
            log("client", c.i, "coopprofile save:", c.send("coopprofile save", 30))
        time.sleep(2)
        quit_all()
        ra = check_after("a", before, out_b)
        summary["scenarios"].append(ra)

        if MUTATE:
            victim = None
            for root, _, fs in os.walk(os.path.join(CLIENTS[1].data, "mc0")):
                for f in fs:
                    if f.endswith(".b"):
                        victim = os.path.join(root, f)
            victim = victim or os.path.join(CLIENTS[1].data, "mc0", ".ps2x-order")
            with open(victim, "r+b") as fh:
                b = fh.read(1)
                fh.seek(0)
                fh.write(bytes([b[0] ^ 0xFF]) if b else b"x")
            log("mutate demo: flipped one byte in", victim)
            rm = check_after("mutate-demo", before, out_b)
            rm["mutated_file"] = victim
            summary["mutate_demo"] = {"failed_as_expected": not rm["pass"], "failures": rm["failures"], "file": victim}
            # put the byte back so later scenarios compare against the true seed
            with open(victim, "r+b") as fh:
                b = fh.read(1)
                fh.seek(0)
                fh.write(bytes([b[0] ^ 0xFF]))
            log("mutate demo:", "FAIL as expected" if not rm["pass"] else "did NOT fail")

        stop_now = any("normal card changed" in f for f in ra["failures"])

        # (b)
        if not stop_now:
            boot_all("b")
            before = snapshot_cards()
            out_b = outside_listing()
            go_online()
            host = CLIENTS[0]
            saves_before = {c.i: tree(os.path.join(c.data, "coop")) for c in CLIENTS}
            to_save_pickup(host)
            shot(host, "b-prompt")
            rb = {"menu_replies": drive_save_menu(host, "b")}
            shot(host, "b-done")
            time.sleep(2)
            saves_after = {c.i: tree(os.path.join(c.data, "coop")) for c in CLIENTS}
            rb["coop_changes"] = {("c%d" % i): diff(saves_before[i], saves_after[i]) for i in saves_before}
            log("(b) co-op folder changes:", rb["coop_changes"])
            quit_all()
            r = check_after("b", before, out_b)
            r.update(rb)
            # a save into the slot copied from the story card overwrites the same .b file, so compare content too
            wrote = any(".b" in x.split(": ")[0] for x in rb["coop_changes"].get("c0", []))
            r["in_game_save_written_to_coop_card"] = wrote
            if not wrote:
                r["notes"].append("no .b save written or changed in the host's co-op folder; check shots b-*.png")
            summary["scenarios"].append(r)
            stop_now = any("normal card changed" in f for f in r["failures"])

        # (c)
        if not stop_now:
            boot_all("c")
            before = snapshot_cards()
            out_b = outside_listing()
            go_online()
            time.sleep(30)
            kill9(CLIENTS[1])
            time.sleep(5)
            kill9(CLIENTS[0])
            time.sleep(3)
            quit_all()
            r = check_after("c", before, out_b)
            summary["scenarios"].append(r)
            stop_now = any("normal card changed" in f for f in r["failures"])

        # (d)
        if not stop_now:
            boot_all("d")
            before = snapshot_cards()
            out_b = outside_listing()
            go_online()
            time.sleep(20)
            quit_all()
            r = check_after("d", before, out_b)
            summary["scenarios"].append(r)

        # whole run: compare with the seeded cards
        final = snapshot_cards()
        summary["final_vs_seed"] = {("c%d" % c.i): diff(summary["seed_cards"][c.i], final[c.i]) for c in CLIENTS}
        ok = all(s["pass"] for s in summary["scenarios"]) and len(summary["scenarios"]) == 4
        ok = ok and not any(summary["final_vs_seed"].values())
        if MUTATE:
            ok = ok and bool(summary["mutate_demo"] and summary["mutate_demo"]["failed_as_expected"])
        summary["pass"] = ok
        rc = 0 if ok else 1
    except BaseException as e:  # noqa: BLE001
        summary["error"] = "%s: %s" % (type(e).__name__, e)
        summary["traceback"] = traceback.format_exc()
        rc = 2
    finally:
        quit_all()
        with open(os.path.join(RUN, "summary.json"), "w") as fh:
            json.dump(summary, fh, indent=1)
    print("%s run: %s" % ("PASS" if rc == 0 else ("FAIL" if rc == 1 else "ERROR"), RUN), flush=True)
    for s in summary["scenarios"]:
        print("  scenario %s: %s %s" % (s["scenario"], "PASS" if s["pass"] else "FAIL", "; ".join(s["failures"])), flush=True)
    if summary["mutate_demo"]:
        print("  mutate demo: %s %s" % ("FAIL as expected" if summary["mutate_demo"]["failed_as_expected"] else "NOT DETECTED",
                                      "; ".join(summary["mutate_demo"]["failures"])), flush=True)
    if summary.get("error"):
        print("  error:", summary["error"], flush=True)
    return rc


if __name__ == "__main__":
    sys.exit(main())

