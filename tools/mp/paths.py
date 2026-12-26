"""Shared paths for the multiplayer harness (tools/mp). Everything is relative to the repository this folder lives in.

  repo:  $MP_REPO, else the repository root (two folders up from tools/mp)
  exe:   $MP_EXE, else REPO/build/sa. An MP_EXE outside this checkout is refused unless MP_EXE_ALLOW_FOREIGN=1
  iso:   $SA_ISO, else iso= in REPO/build/sa.ini, else iso= in REPO/sa.ini
  runs:  $MP_RUNS, else tools/mp/runs (git-ignored)
  ports: $MP_PORT_OFFSET added to every control / net port, so two checkouts can be told apart if ever needed (default 0)
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(1, os.path.join(REPO_ROOT, "tools"))  # the shared modules: netview, gamectl


def repo():
    return os.path.abspath(os.environ.get("MP_REPO") or REPO_ROOT)


_exe_printed = False


def exe(r=None):
    """The game binary: REPO/build/sa of the checkout this harness lives in, unless MP_EXE names another.
    An MP_EXE outside that checkout is refused (it once made a worktree's probes silently test another
    worktree's build), unless MP_EXE_ALLOW_FOREIGN=1. Prints the path once, so every run's output shows it."""
    global _exe_printed
    env = os.environ.get("MP_EXE")
    path = os.path.abspath(env) if env else os.path.join(r or repo(), "build", "sa")
    if env:
        root = os.path.realpath(REPO_ROOT)
        real = os.path.realpath(path)
        if not (real == root or real.startswith(root + os.sep)) and os.environ.get("MP_EXE_ALLOW_FOREIGN") != "1":
            raise SystemExit("error: MP_EXE=%s is outside this checkout (%s); unset it to test this checkout's build/sa, "
                             "or set MP_EXE_ALLOW_FOREIGN=1 to use it on purpose" % (path, root))
    if not _exe_printed:
        _exe_printed = True
        import sys
        print("exe:", path, "(MP_EXE)" if env else "(this checkout)", flush=True)
    return path


def iso(r=None):
    if os.environ.get("SA_ISO"):
        return os.environ["SA_ISO"]
    r = r or repo()
    for p in (os.path.join(r, "build", "sa.ini"), os.path.join(r, "sa.ini")):
        if os.path.exists(p):
            for line in open(p, errors="replace"):
                m = re.match(r"\s*iso\s*=\s*(.+?)\s*$", line)
                if m:
                    return m.group(1).strip('"')
    raise SystemExit("error: no disc image: set SA_ISO or iso= in build/sa.ini")


def runs():
    d = os.environ.get("MP_RUNS") or os.path.join(HERE, "runs")
    os.makedirs(d, exist_ok=True)
    return d


def port(p):
    return int(p) + int(os.environ.get("MP_PORT_OFFSET", "0"))


def no_portmap():
    """Test hosts must not ask Sean's router to open a port (SA_NET_NO_PORTMAP, honoured by the game when it is 1)."""
    os.environ["SA_NET_NO_PORTMAP"] = "1"


def gamectl(r=None):
    import sys
    sys.path.insert(0, os.path.join(r or repo(), "tools"))
    cap_fps()


def cap_fps():
    """MP_FPS_CAP=<n>: cap every hidden game at n fps once its control channel answers (e.g. 30 while Sean uses the Mac).
    Unset: no change."""
    cap = os.environ.get("MP_FPS_CAP")
    if not cap:
        return
    import gamectl
    HG = gamectl.HiddenGame
    if getattr(HG, "_mp_capped", False):
        return
    orig_wait = HG.wait

    def wait(self, *a, **k):
        ok = orig_wait(self, *a, **k)
        if ok:
            try:
                self.send("timing cap %s" % cap, 10)
            except Exception:  # noqa: BLE001
                pass
        return ok

    HG.wait = wait
    HG._mp_capped = True
