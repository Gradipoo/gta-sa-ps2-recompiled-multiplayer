#!/usr/bin/env python3
"""N-client co-op harness for the GTA SA multiplayer fork (1 host + N-1 joiners, all hidden, on one machine).

    python3 tools/mp/mp.py -n 4            # repo = the repository root, exe = REPO/build/sa, iso = $SA_ISO or iso= in REPO/build/sa.ini
    python3 mp.py -n 3 --repo PATH --exe PATH --iso PATH --out DIR --base-port 47800 --net-port 7780

Each client gets its own control port (base-port + i), its own fresh data dir and work dir under the run dir
(OUT/YYYYmmdd-HHMMSS-nN/). Clients boot in parallel, are staged near each other (default Grove St), the host runs
'net host', joiners 'net join 127.0.0.1:PORT'. Then per client: net status, puppet list, networld, perf, screenshot.
Asserts: every client sees N-1 puppets and N-1 active remote players; the host's status lists N-1 active players (N incl.
itself); every process is still alive; no crash reports. Writes summary.json in the run dir. Always shuts down every game.
Exit code 0 = pass, 1 = assertion failure, 2 = harness error.
"""
import argparse
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import threading
import time
import traceback

HERE = os.path.dirname(os.path.abspath(__file__))
LOOKS = ["buff", "stubby", "giraffe", "bighead", "weak", "pinhead", "gorilla", "elongated", "shortneck", "normal"]


def iso_from_ini(repo):
    for p in (os.path.join(repo, "build", "sa.ini"), os.path.join(repo, "sa.ini")):
        if os.path.exists(p):
            for line in open(p, errors="replace"):
                m = re.match(r"\s*iso\s*=\s*(.+?)\s*$", line)
                if m:
                    return m.group(1).strip('"')
    return None


def parse_args():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("-n", type=int, default=3, help="number of clients incl. the host (2..8; the machine has 4 game slots)")
    ap.add_argument("--repo", default=None, help="repository root (default: the repo this script is in, or $MP_REPO)")
    ap.add_argument("--exe", help="game binary (default REPO/build/sa)")
    ap.add_argument("--iso", help="disc image (default iso= of REPO/build/sa.ini)")
    ap.add_argument("--out", default=None, help="run folders go here (default tools/mp/runs or $MP_RUNS)")
    ap.add_argument("--base-port", type=int, default=47800, help="control ports base-port .. base-port+N-1")
    ap.add_argument("--net-port", type=int, default=7780)
    ap.add_argument("--pos", default="2495.0,-1682.0,13.4", help="staging spot x,y,z (default Grove St)")
    ap.add_argument("--settle", type=float, default=15.0, help="seconds after the last join before measuring")
    ap.add_argument("--join-timeout", type=float, default=90.0, help="seconds to wait for everyone to see everyone")
    ap.add_argument("--boot-timeout", type=float, default=900.0)
    ap.add_argument("--perf-samples", type=int, default=5)
    ap.add_argument("--keep-exe", action="store_true", help="keep each client's copied binary (140 MB each)")
    ap.add_argument("--stagger", type=float, default=2.0, help="seconds between game starts")
    a = ap.parse_args()
    import paths
    a.repo = os.path.abspath(a.repo or paths.repo())
    a.exe = a.exe or paths.exe(a.repo)
    a.iso = a.iso or paths.iso(a.repo)
    a.base_port = paths.port(a.base_port)
    a.net_port = paths.port(a.net_port)
    return a


class Client:
    def __init__(self, i, game, host):
        self.i, self.g, self.host = i, game, host
        self.boot_ok, self.boot_s, self.boot_err = False, None, None
        self.join_reply = None
        self.result = {}


def num(s, key):
    m = re.search(r"\b%s=([-\d.]+)" % re.escape(key), s or "")
    return float(m.group(1)) if m else None


def net_view(status):
    """Active remote players listed by 'net status'."""
    rows = re.findall(r"\| player (\d+) active=(\d) puppet=(-?\d+) pos=([-\d.]+),([-\d.]+),([-\d.]+)", status or "")
    return [{"id": int(r[0]), "active": r[1] == "1", "puppet": int(r[2]), "pos": [float(r[3]), float(r[4]), float(r[5])]}
            for r in rows]


def puppet_count(reply):
    m = re.match(r"ok (\d+)", reply or "")
    return int(m.group(1)) if m else None


def safe(fn, *a, **k):
    try:
        return fn(*a, **k)
    except BaseException as e:  # noqa: BLE001 - gamectl.died() raises SystemExit
        return "error %s: %s" % (type(e).__name__, e)


def stage(g, x, y, z):
    r = g.send("native 01F5 0 $")
    h = r.split()[1].split("(")[0]
    g.send("native 00A1 %s %.2ff %.2ff %.2ff" % (h, x, y, z))
    g.send("native 0173 %s 0.0f" % h)
    time.sleep(3)
    g.send("native 0373")
    return h


def boot(c, timeout):
    t0 = time.time()
    try:
        if not c.g.wait(timeout):
            raise RuntimeError("control channel never answered")
        if not c.g.wait_player(timeout):
            raise RuntimeError("no player ped")
        c.g.skip_cutscenes(240)
        time.sleep(3)
        c.boot_ok = True
    except BaseException as e:  # noqa: BLE001
        c.boot_err = "%s: %s" % (type(e).__name__, e)
    c.boot_s = round(time.time() - t0, 1)


LOG_MARKS = {  # per-client counts of log lines worth seeing in every run
    "cutscene_loads": "[sa-overlay] load cutscene.nm",
    "clothes_loads": "[sa-overlay] load clothes.nm",
    "freezeA_deferred": "freezeA guard:",
    "looks_held": "held back while",
    "looks_reposted": "held-back look(s) posted again",
    "info_unfinished": "CPlayerInfo::Process returned unfinished",
    "info_finished": "CPlayerInfo::Process finished",
    "info_cut_short": "CPlayerInfo::Process finish cut short",
    "process_midway": "info original left mid-way",
    "process_resumed": "RESUME mid-Process",
    "watch_changes": "] WATCH [",
    "missing_target": "guest-branch:missing-target",
    "dormant_main": "thread 1 -> dormant",
}


def log_counts(path):
    out = dict.fromkeys(LOG_MARKS, 0)
    try:
        with open(path, errors="replace") as fh:
            for line in fh:
                for k, m in LOG_MARKS.items():
                    if m in line:
                        out[k] += 1
    except OSError:
        pass
    return out


def crash_files(root):
    out = []
    for d, _, files in os.walk(root):
        for f in files:
            if f.startswith("crash") or f.endswith((".ips", ".crash")) or os.path.basename(d) == "crashes":
                out.append(os.path.join(d, f))
    return out


def main():
    a = parse_args()
    sys.path.insert(0, os.path.join(a.repo, "tools"))
    import paths
    paths.no_portmap()  # test hosts never ask the router to open a port
    a.out = a.out or paths.runs()
    paths.cap_fps()
    from gamectl import HiddenGame  # noqa: E402

    for what, p in (("exe", a.exe), ("iso", a.iso)):
        if not p or not os.path.exists(p):
            print("error: %s not found: %s" % (what, p))
            return 2
    n = a.n
    if not 2 <= n <= 8:
        print("error: -n must be 2..8 (co-op has 8 seats)")
        return 2
    x0, y0, z0 = (float(v) for v in a.pos.split(","))
    run = os.path.join(a.out, time.strftime("%Y%m%d-%H%M%S") + "-n%d" % n)
    os.makedirs(run)
    shots = os.path.join(run, "shots")
    os.makedirs(shots)
    t_start = time.time()
    summary = {"n": n, "exe": a.exe, "repo": a.repo, "run_dir": run, "started": time.strftime("%Y-%m-%d %H:%M:%S %Z"),
               "errors": [], "failures": [], "clients": []}
    try:
        summary["commit"] = subprocess.check_output(["git", "-C", a.repo, "rev-parse", "--short", "HEAD"], text=True).strip()
    except Exception:  # noqa: BLE001
        summary["commit"] = None
    clients = []

    def log(*m):
        print("[%6.1fs]" % (time.time() - t_start), *m, flush=True)

    try:
        for i in range(n):
            data = os.path.join(run, "data", "c%d" % i)
            for sub in ("cache", "mc0", "mc1"):
                os.makedirs(os.path.join(data, sub))
            g = HiddenGame(a.exe, a.iso, data, a.base_port + i, keep=True, work=os.path.join(run, "c%d" % i),
                           kept_note=None, timeout=60.0)
            clients.append(Client(i, g, i == 0))
            log("started client", i, "pid", g.proc.pid, "port", a.base_port + i)
            time.sleep(a.stagger)

        threads = [threading.Thread(target=boot, args=(c, a.boot_timeout), daemon=True) for c in clients]
        for t in threads:
            t.start()
        for t in threads:
            t.join()
        for c in clients:
            log("client", c.i, "boot", "ok" if c.boot_ok else "FAILED " + str(c.boot_err), "%ss" % c.boot_s)
        if not all(c.boot_ok for c in clients):
            summary["errors"].append("boot failed: " + ", ".join("c%d %s" % (c.i, c.boot_err) for c in clients if not c.boot_ok))
            raise RuntimeError("boot failed")

        for c in clients:  # a small ring around the spot, 2 m apart
            dx, dy = (c.i % 2) * 2.0, (c.i // 2) * 2.0
            safe(stage, c.g, x0 + dx, y0 + dy, z0)

        host = clients[0]
        host.join_reply = safe(host.g.send, "net host %d %s" % (a.net_port, LOOKS[0]), 30)
        log("host:", host.join_reply)
        time.sleep(3)
        for c in clients[1:]:
            c.join_reply = safe(c.g.send, "net join 127.0.0.1:%d %s" % (a.net_port, LOOKS[c.i % len(LOOKS)]), 30)
            log("client", c.i, "join:", c.join_reply)
            time.sleep(3)

        t_join = time.time()
        everyone = False
        while time.time() - t_join < a.join_timeout:
            ok = True
            for c in clients:
                st = safe(c.g.send, "net status", 20)
                act = [p for p in net_view(st) if p["active"]]
                if len(act) != n - 1:
                    ok = False
            if ok:
                everyone = True
                break
            time.sleep(2)
        summary["all_connected_s"] = round(time.time() - t_join, 1) if everyone else None
        log("everyone sees everyone:", everyone, summary["all_connected_s"])
        time.sleep(a.settle)

        for c in clients:
            r = c.result
            r["client"] = c.i
            r["role"] = "host" if c.host else "joiner"
            r["port"] = c.g.port
            r["boot_s"] = c.boot_s
            r["join_reply"] = c.join_reply
            r["alive"] = c.g.proc is not None and c.g.proc.poll() is None
            if not r["alive"]:
                r["exit_code"] = c.g.proc.returncode if c.g.proc else None
                continue
            t1 = safe(c.g.send, "trainer ticks", 10)
            time.sleep(2.0)
            t2 = safe(c.g.send, "trainer ticks", 10)
            m1, m2 = re.match(r"ok (\d+)", t1 or ""), re.match(r"ok (\d+)", t2 or "")
            r["game_frames_per_s"] = (int(m2.group(1)) - int(m1.group(1))) / 2.0 if m1 and m2 else None
            r["frames_advancing"] = bool(m1 and m2 and int(m2.group(1)) > int(m1.group(1)))
            r["net_status"] = safe(c.g.send, "net status", 20)
            r["puppet_list"] = safe(c.g.send, "puppet list", 20)
            r["networld"] = safe(c.g.send, "networld", 20)
            r["trainer_status"] = safe(c.g.send, "trainer status", 20)
            fps, host_fps, frame_ms, audio_ms = [], [], [], []
            for _ in range(a.perf_samples):
                p = safe(c.g.send, "perf", 20)
                for lst, key in ((fps, "game_fps"), (host_fps, "host_fps"), (frame_ms, "frame_ms"), (audio_ms, "audio_ms")):
                    v = num(p, key)
                    if v is not None:
                        lst.append(v)
                time.sleep(1.0)
            r["perf_last"] = p
            r["game_fps"] = fps
            r["game_fps_mean"] = round(sum(fps) / len(fps), 1) if fps else None
            r["host_fps_mean"] = round(sum(host_fps) / len(host_fps), 1) if host_fps else None
            r["frame_ms_mean"] = round(sum(frame_ms) / len(frame_ms), 1) if frame_ms else None
            r["audio_ms_mean"] = round(sum(audio_ms) / len(audio_ms), 1) if audio_ms else None
            shot = os.path.join(shots, "c%d_%s.png" % (c.i, r["role"]))
            r["screenshot"] = shot if safe(c.g.send, "screenshot " + shot, 120).startswith("ok") else None
            view = net_view(r["net_status"])
            r["remote_players_active"] = sum(1 for p in view if p["active"])
            r["remote_players"] = view
            r["puppets"] = puppet_count(r["puppet_list"])
            r["status_head"] = (r["net_status"] or "").split(" me=")[0]
            r["me"] = int(num(r["net_status"], "me")) if num(r["net_status"], "me") is not None else None

        # assertions
        for c in clients:
            r = c.result
            tag = "c%d(%s)" % (c.i, r.get("role"))
            if not r.get("alive"):
                summary["failures"].append("%s process died (exit %s)" % (tag, r.get("exit_code")))
                continue
            if not r.get("frames_advancing"):
                summary["failures"].append("%s game thread stopped (game frames not advancing: %s/s)" % (tag, r.get("game_frames_per_s")))
            if r.get("puppets") != n - 1:
                summary["failures"].append("%s sees %s puppets, want %d" % (tag, r.get("puppets"), n - 1))
            dead = [h for h in re.findall(r"hp=(-?[\d.]+)", r.get("puppet_list") or "") if float(h) <= 0]
            if dead:
                summary["failures"].append("%s sees %d dead puppet(s) (hp 0) while every player is alive" % (tag, len(dead)))
            if r.get("remote_players_active") != n - 1:
                summary["failures"].append("%s net status lists %s active remote players, want %d"
                                           % (tag, r.get("remote_players_active"), n - 1))
        h = clients[0].result
        if h.get("alive") and (h.get("remote_players_active") or 0) + 1 != n:
            summary["failures"].append("host sees %s players incl. itself, want %d" % ((h.get("remote_players_active") or 0) + 1, n))
        ids = sorted(c.result.get("me") for c in clients if c.result.get("me") is not None)
        if len(set(ids)) != len(ids):
            summary["failures"].append("duplicate player ids: %s" % ids)
        # freeze A fix: a look held back while a cutscene had cutscene.nm loaded must be applied once the cutscene is over
        for c in clients:
            lc = log_counts(c.g.log_path)
            if lc["looks_held"] and not lc["looks_reposted"] and c.result.get("alive"):
                log("client", c.i, "has", lc["looks_held"], "held-back looks: skipping its cutscene to check they apply")
                safe(c.g.skip_cutscenes, 120)
                t0 = time.time()
                while time.time() - t0 < 30 and not log_counts(c.g.log_path)["looks_reposted"]:
                    time.sleep(1)
                time.sleep(3)
                lc = log_counts(c.g.log_path)
                c.result["held_looks_checked"] = lc["looks_reposted"]
                if not lc["looks_reposted"]:
                    summary["failures"].append("c%d held-back looks never applied after its cutscene" % c.i)
                tick = lambda: (lambda m: int(m.group(1)) if m else None)(re.match(r"ok (\d+)", safe(c.g.send, "trainer ticks", 10) or ""))
                f1 = tick()
                time.sleep(2)
                f2 = tick()
                log("client", c.i, "after the cutscene: reposted", lc["looks_reposted"], "ticks", f1, "->", f2)
                if f1 is None or f2 is None or f2 <= f1:
                    summary["failures"].append("c%d game thread stopped after its held-back looks were applied" % c.i)
                time.sleep(8)
                for d in clients:
                    if d.result.get("alive"):
                        hps = re.findall(r"hp=(-?[\d.]+)", safe(d.g.send, "puppet list", 20) or "")
                        if any(float(h) <= 0 for h in hps):
                            summary["failures"].append("c%d sees a dead puppet (hp %s) after c%d's cutscene" % (d.i, hps, c.i))
    except BaseException as e:  # noqa: BLE001
        if not summary["errors"]:
            summary["errors"].append("%s: %s" % (type(e).__name__, e))
        summary["traceback"] = traceback.format_exc()
    finally:
        for c in clients:
            safe(c.g.send, "net leave", 10)
        for c in clients:
            safe(c.g.stop)
        # anything still running from this run dir (the copied binaries live there)
        try:
            out = subprocess.run(["pgrep", "-f", run], capture_output=True, text=True).stdout.split()
            for pid in out:
                if int(pid) != os.getpid():
                    os.kill(int(pid), signal.SIGKILL)
            summary["leftover_killed"] = out
        except Exception as e:  # noqa: BLE001
            summary["errors"].append("cleanup: %s" % e)
        summary["crash_files"] = crash_files(run)
        if summary["crash_files"]:
            summary["failures"].append("crash reports: %s" % summary["crash_files"])
        for c in clients:
            c.result.setdefault("client", c.i)
            c.result.setdefault("boot_s", c.boot_s)
            c.result.setdefault("boot_err", c.boot_err)
            c.result["log"] = c.g.log_path
            c.result["log_counts"] = log_counts(c.g.log_path)
            log("client", c.i, "log:", " ".join("%s=%s" % kv for kv in c.result["log_counts"].items()))
            # permanent regression checks (freeze A: a call into an overlay that is not loaded; freeze B: a jump to 0; any stopped thread)
            lc, tag = c.result["log_counts"], "c%d" % c.i
            if lc["missing_target"]:
                summary["failures"].append("%s guest call into missing code (missing_target=%d: an overlay swapped out?)" % (tag, lc["missing_target"]))
            rf = 0  # GSC-9: the disc-streaming module prints "read request failed" and retries forever when sceCdRead refuses
            try:
                with open(c.g.log_path, errors="replace") as fh:
                    rf = sum(1 for line in fh if "read request failed" in line)
            except OSError:
                pass
            c.result["read_request_failed"] = rf
            if rf:
                summary["failures"].append("%s log has %d 'read request failed' disc-read lines (see [cdread] lines for the refused request)" % (tag, rf))
            if lc["dormant_main"]:
                summary["failures"].append("%s main guest thread went dormant (dormant_main=%d)" % (tag, lc["dormant_main"]))
            if lc["info_unfinished"] != lc["info_finished"] + lc["info_cut_short"]:
                summary["failures"].append("%s CPlayerInfo::Process returned unfinished %d times, finished %d, cut short %d"
                                           % (tag, lc["info_unfinished"], lc["info_finished"], lc["info_cut_short"]))
            summary["clients"].append(c.result)
            if not a.keep_exe:
                game = os.path.join(c.g.work, "game")
                if os.path.exists(game):
                    os.remove(game)
        summary["wall_s"] = round(time.time() - t_start, 1)
        summary["pass"] = not summary["failures"] and not summary["errors"]
        with open(os.path.join(run, "summary.json"), "w") as fh:
            json.dump(summary, fh, indent=1)
        log("PASS" if summary["pass"] else "FAIL", "summary:", os.path.join(run, "summary.json"))
        for f in summary["failures"] + summary["errors"]:
            log("  -", f)
    return 0 if summary["pass"] else (2 if summary["errors"] else 1)


if __name__ == "__main__":
    sys.exit(main())
