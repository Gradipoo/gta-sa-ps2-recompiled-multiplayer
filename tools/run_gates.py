#!/usr/bin/env python3
"""The merge gates (docs/HELPERS.md "The gates"): the table of gates and the runner behind
tools/hooks/pre-merge-gates.sh.

    python3 tools/run_gates.py [--set commit|merge] [--hook NAME] [--json OUT] [--list]

  commit  the fast set (pre-commit hook): what is cheap and needs no game
  merge   every gate (pre-merge-commit hook, tools/release_check.py): the commit set plus the checks of mods, packs, the
          layout of the F2 page, the claims file ...

One line per gate: ok / FAIL / SKIP. A gate that cannot run (its tool is not in this tree, the game is not built) prints SKIP
and the reason; in the merge set a SKIP counts as NOT passed (exit 1) unless the gate is in ALLOWED_SKIPS (with its reason).
SA_GATES_TABLE=file.json replaces the table (the guard tests use it). A hook run on a branch that lacks a tool (an older branch) does not block on that missing file: it prints it and goes on.
A gate that runs longer than its timeout is a FAIL. `SA_GATES_ONLY="a b"` / `SA_GATES_SKIP="a b"` pick gates by hand (shown
as "skip (asked)"; --json records them as "skipped (asked)", which release_check does not accept).
Exit 0: every run gate passed (and, for merge, none was skipped without an allowance). 1 otherwise.
"""
import argparse
import json
import os
import signal
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))

ALL = ("commit", "merge")
# a timeout catches a HANG, not a slow machine: the shared PC runs at load 50-80 at times (a gate that takes 15 s alone took 120 s there)
SLOW = 300
VERY_SLOW = 600

# name, command ({py} = this python, {oldpy} = the oldest python at hand), sets, timeout (s), files the gate needs in the tree
# ("game" = the built game). Keep the commit set as fast as it is: a gate that is slow or needs a build goes to merge only.
GATES = [
    ("duplicates", "{py} tools/check_duplicates.py", ALL, SLOW, ["tools/check_duplicates.py"]),
    ("platform_rules", "env SA_DUPCHECK=0 {py} tools/check_platform_rules.py", ALL, SLOW, ["tools/check_platform_rules.py"]),
    ("docs", "{py} tools/check_docs.py", ALL, SLOW, ["tools/check_docs.py"]),
    ("offline_setup", "{py} tools/gen_offline_setup.py --check", ALL, SLOW, ["tools/gen_offline_setup.py"]),
    ("features", "{py} tools/gen_features.py --check", ALL, SLOW, ["tools/gen_features.py"]),
    ("i18n", "{py} tools/i18n.py check-all", ALL, SLOW, ["tools/i18n.py", "tools/i18n_game.py"]),
    # merge only: minutes on a busy machine, and a commit hook that takes minutes gets skipped with --no-verify
    ("unittest", "{py} -m unittest discover -s tests/tools -q", ("merge",), VERY_SLOW, ["tests/tools"]),
    # every tool must run on the oldest Python start.sh accepts, and the build's own tests pass on it
    ("old_python", "{oldpy} -I tools/py_compat_check.py && {oldpy} -m unittest discover -s tests/tools -p 'test_py_compat.py' -q",
     ALL, SLOW, ["tools/py_compat_check.py"]),
    ("env_switches", "{py} tools/env_switch_check.py", ALL, SLOW, ["tools/env_switch_check.py"]),
    ("new_functions", "{py} tools/new_function_check.py --quiet", ("merge",),  # compares with all of main: as slow as unittest
     SLOW, ["tools/new_function_check.py"]),
    ("shaders", "{py} tools/shaderc.py --check --quiet", ALL, SLOW, ["tools/shaderc.py"]),  # passes as "skipped" without compilers
    ("privacy_hosts", "{py} tools/privacy_hosts_check.py", ALL, SLOW, ["tools/privacy_hosts_check.py"]),
    ("pack_abi", "{py} tools/pack_abi_check.py", ALL, SLOW, ["tools/pack_abi_check.py"]),
    ("tool_key_texts", "{py} tools/keymap_check.py --texts", ALL, SLOW, ["tools/keymap_check.py"]),  # no text names a plain tool key without "old mode"
    # no CMake file needs a path that a package leaves out
    ("package_paths", "{py} tools/package_paths_check.py", ALL, SLOW, ["tools/package_paths_check.py"]),
    # every folder of modes/ played by made-up players: two small test programs, then seconds
    ("modes", "{py} tools/mode_check.py", ("merge",), SLOW, ["tools/mode_check.py", "modes/lib/mode.lua"]),
    ("race_mod", "{py} tools/race_mod_check.py", ("merge",), SLOW, ["tools/race_mod_check.py"]),
    # merge only: they look, measure or list; none needs a disc. f2_layout needs the built game.
    ("claims", "{py} tools/claims_check.py", ("merge",), SLOW, ["tools/claims_check.py", "docs/compat_claims.json"]),
    ("f2_layout", "{py} tools/f2_layout_check.py", ("merge",), SLOW, ["tools/f2_layout_check.py", "game"]),
    ("pack_status", "{py} tools/pack_status_check.py --no-launcher", ("merge",), SLOW, ["tools/pack_status_check.py"]),
    ("device_pack", "{py} tools/device_pack_check.py", ("merge",), SLOW, ["tools/device_pack_check.py"]),
    ("vu1_lean", "{py} tools/vu1_lean_check.py", ("merge",), SLOW, ["tools/vu1_lean_check.py"]),
    ("mods_gamefolder", "{py} tools/mods_gamefolder_check.py", ("merge",), SLOW, ["tools/mods_gamefolder_check.py"]),
    ("mods_parity", "{py} tools/mods_parity_check.py", ("merge",), SLOW, ["tools/mods_parity_check.py"]),
    ("modmgr_verdict", "{py} tools/modmgr_verdict_check.py", ("merge",), SLOW, ["tools/modmgr_verdict_check.py"]),
    ("modkeys", "{py} tools/modkeys_check.py", ("merge",), SLOW, ["tools/modkeys_check.py"]),
    ("mod_meta", "{py} tools/mod_meta_check.py", ("merge",), SLOW, ["tools/mod_meta_check.py"]),
    ("modprofiles", "{py} tools/modprofiles_check.py", ("merge",), SLOW, ["tools/modprofiles_check.py"]),
    ("update_check", "{py} tools/update_check.py", ("merge",), SLOW, ["tools/update_check.py"]),
    ("overlay_exits", "{py} tools/overlay_exits_check.py", ("merge",), SLOW, ["tools/overlay_exits_check.py"]),
    ("debug_platform", "{py} tools/debug_platform_check.py", ("merge",), SLOW, ["tools/debug_platform_check.py"]),
    ("net", "{py} tools/net_check.py", ("merge",), SLOW, ["tools/net_check.py"]),  # packets and sessions on 127.0.0.1
    ("net_meet", "{py} tools/net_meet_check.py", ("merge",), SLOW, ["tools/net_meet_check.py"]),  # the meeting point: the server's own tests, then the game's side with it
    ("look", "{py} tools/look_check.py", ("merge",), SLOW, ["tools/look_check.py"]),
    ("frame_limit", "{py} tools/frame_limit_check.py", ("merge",), SLOW, ["tools/frame_limit_check.py"]),
]

# gates that may be SKIP in the merge set without failing it: name -> why
ALLOWED_SKIPS = {
    "shaders": "needs shader compilers (Metal / DXC / glslang) that not every machine has; docs/SHADERS.md names the machine that checks them",
    "net_meet": "needs Node for the server; docs/MULTIPLAYER.md names it as a check to run after a change there",
}

SKIP_EXIT = 77  # a gate's own exit code for "I could not run"; its last line is the reason


def python_cmds(env=None):
    env = env if env is not None else os.environ
    py = env.get("PYTHON") or sys.executable or "python3"
    oldpy = env.get("OLDPY") or "/usr/bin/python3"
    try:
        ok = subprocess.run([oldpy, "-c", "pass"], capture_output=True).returncode == 0
    except OSError:
        ok = False
    return py, (oldpy if ok else py)


def game_exe():
    try:
        import toolchain as tc
        return tc.SA_EXE
    except Exception:  # a tree without the build tools
        return os.path.join("build", "sa")


def select(gates, which):
    return [g for g in gates if which in g[2]]


def skip_reason(gate, root):
    """-> (kind, reason) when the gate cannot run in this tree ("absent": the branch lacks the tool; "needs": a build is missing)."""
    for f in gate[4]:
        if f == "game":
            exe = game_exe()
            if not os.path.isfile(exe):
                return "needs", "the game is not built (%s): python3 tools/build.py" % exe
        elif not os.path.exists(os.path.join(root, f)):
            if f.startswith("build/"):
                return "needs", "this tree has no %s: it is built or made by a tool (the build, a pack ...), not a missing branch file" % f
            return "absent", "this tree has no %s (an older branch?)" % f
    return None


def run_one(gate, root, py, oldpy, env):
    name, cmd, _sets, timeout, _files = gate
    cmd = cmd.format(py=py, oldpy=oldpy)
    start = time.time()
    p = subprocess.Popen(cmd, shell=True, cwd=root, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env,
                         start_new_session=True)
    try:
        out = p.communicate(timeout=timeout)[0]
        rc = p.returncode
        timed_out = False
    except subprocess.TimeoutExpired:
        try:
            os.killpg(p.pid, signal.SIGKILL)
        except OSError:
            p.kill()
        out = p.communicate()[0] or b""
        rc, timed_out = 124, True
    text = out.decode("utf-8", "replace")
    lines = [ln for ln in text.splitlines() if ln.strip()]
    last = lines[-1][:110] if lines else ""
    secs = int(time.time() - start)
    if timed_out:
        return {"name": name, "status": "FAIL", "rc": rc, "secs": secs, "reason": "TIMEOUT after %ds" % timeout, "command": cmd,
                "tail": "\n".join(lines[-40:])}
    if rc == SKIP_EXIT:
        return {"name": name, "status": "SKIP", "kind": "needs", "rc": rc, "secs": secs, "reason": last or "the gate could not run",
                "command": cmd, "tail": ""}
    return {"name": name, "status": "ok" if rc == 0 else "FAIL", "rc": rc, "secs": secs, "reason": last, "command": cmd,
            "tail": "\n".join(lines[-40:])}


def run_all(root, which="commit", hook=None, gates=None, env=None, only="", skip="", allow="", jobs=8, out=print):
    """Runs the gates of one set. -> (exit code, [result dicts]). Results are in table order."""
    env = dict(env if env is not None else os.environ)
    py, oldpy = python_cmds(env)
    chosen = select(gates if gates is not None else GATES, which)
    only_l, skip_l, allow_l = only.split(), skip.split(), allow.split()
    results = [None] * len(chosen)
    todo = []
    for i, g in enumerate(chosen):
        name = g[0]
        if (only_l and name not in only_l) or name in skip_l:
            results[i] = {"name": name, "status": "skipped (asked)", "kind": "asked", "rc": None, "secs": 0,
                          "reason": "left out by SA_GATES_ONLY / SA_GATES_SKIP", "command": g[1]}
            continue
        why = skip_reason(g, root)
        if why:
            results[i] = {"name": name, "status": "SKIP", "kind": why[0], "rc": None, "secs": 0, "reason": why[1], "command": g[1]}
            continue
        todo.append(i)
    started = time.time()
    with ThreadPoolExecutor(max_workers=max(1, jobs)) as ex:
        futs = {i: ex.submit(run_one, chosen[i], root, py, oldpy, env) for i in todo}
        for i, f in futs.items():
            results[i] = f.result()
    merge = which == "merge"
    failed, not_passed = [], []
    for r in results:
        tag = r["status"]
        if tag == "ok":
            out("  ok    %-16s %3ss  %s" % (r["name"], r["secs"], r["reason"]))
        elif tag == "FAIL":
            out("  FAIL  %-16s %3ss  %s" % (r["name"], r["secs"], r["reason"]))
            failed.append(r["name"])
        elif tag == "SKIP":
            allowed = r["name"] in ALLOWED_SKIPS or r["name"] in allow_l
            tolerated = allowed or (hook and r.get("kind") == "absent")
            out("  SKIP  %-16s %s%s" % (r["name"], r["reason"], "  [allowed: %s]" % (ALLOWED_SKIPS.get(r["name"]) or "SA_GATES_ALLOW_SKIP")
                                        if allowed else ("  [not blocking: older branch]" if tolerated else "")))
            r["allowed"] = bool(allowed)
            if merge and not tolerated:
                not_passed.append(r["name"])
        else:
            out("  skip  %-16s (asked)" % r["name"])
    for r in results:
        if r["status"] == "FAIL":
            out("\n---- %s: %s (last 40 lines) ----\n%s" % (r["name"], r["command"], r.get("tail", "")))
    total = int(time.time() - started)
    if failed or not_passed:
        if failed:
            out("\ngates (%s): FAILED: %s (%ds). Fix them; run one again with: SA_GATES_ONLY=\"<name>\" sh tools/hooks/pre-merge-gates.sh --set %s"
                % (which, " ".join(failed), total, which))
        if not_passed:
            out("\ngates (%s): NOT PASSED, could not run: %s. A gate that did not run is not a pass: build / fetch what the SKIP line names, "
                "or (a deliberate exception) SA_GATES_ALLOW_SKIP=\"<name>\" and say why in the report." % (which, " ".join(not_passed)))
        if hook:
            out("(a deliberate exception: git commit --no-verify, and say why in the report)")
        return 1, results
    left_out = [r["name"] for r in results if r["status"] not in ("ok", "SKIP")]
    if left_out:
        out("gates (%s): %d passed, %d LEFT OUT on request: this is not a full pass (%ds)"
            % (which, sum(1 for r in results if r["status"] == "ok"), len(left_out), total))
    else:
        out("gates (%s): all passed (%ds)" % (which, total))
    return 0, results


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--set", choices=ALL, dest="which")
    ap.add_argument("--hook", help="the git hook that runs this (pre-commit: commit set, or the merge set while a merge is being concluded; pre-merge-commit: merge set)")
    ap.add_argument("--json", help="write the results here")
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--root", help="the checkout (default: the one the current folder is in)")
    a = ap.parse_args(argv)
    # git runs pre-merge-commit only for a merge without conflicts; one whose conflicts were resolved ends in `git commit`
    merging = a.hook == "pre-commit" and subprocess.run(["git", "rev-parse", "-q", "--verify", "MERGE_HEAD"], capture_output=True).returncode == 0
    which = a.which or ("merge" if a.hook == "pre-merge-commit" or merging else "commit")
    if a.list:
        for g in select(GATES, which):
            print("%-16s %s" % (g[0], g[1].format(py="python3", oldpy="/usr/bin/python3")))
        return 0
    gates = None
    if os.environ.get("SA_GATES_TABLE"):  # tests: a JSON list of [name, command, [sets], timeout, [files]] instead of GATES
        with open(os.environ["SA_GATES_TABLE"], encoding="utf-8") as f:
            gates = [tuple(g) for g in json.load(f)]
    root = a.root or subprocess.run(["git", "rev-parse", "--show-toplevel"], capture_output=True, text=True).stdout.strip() or os.getcwd()
    os.chdir(root)
    head = subprocess.run(["git", "rev-parse", "--abbrev-ref", "HEAD"], capture_output=True, text=True).stdout.strip()
    print("gates (%s)%s: %s in %s" % (which, " (%s hook)" % a.hook if a.hook else "", head, root))
    rc, results = run_all(root, which, a.hook, gates=gates, only=os.environ.get("SA_GATES_ONLY", ""), skip=os.environ.get("SA_GATES_SKIP", ""),
                          allow=os.environ.get("SA_GATES_ALLOW_SKIP", ""), jobs=int(os.environ.get("SA_GATES_JOBS", "8") or 8))
    if a.json:
        with open(a.json, "w", encoding="utf-8") as f:
            json.dump({"set": which, "exit": rc, "gates": [{k: v for k, v in r.items() if k != "tail"} for r in results]}, f, indent=1)
    return rc


if __name__ == "__main__":
    sys.exit(main())
