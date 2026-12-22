#!/usr/bin/env python3
"""The launcher undoes a cut-short mod install when it starts (a Cancel on Windows ends the process, so the tool's own clean-up never runs).

Runs GTASALauncher hidden (--screenshot, never a window) on the Mods page with a scratch SA_MODS_DIR that a killed install left
behind (a half-moved part, an older part set aside, the journal, the staging folder; made-up files only) and reads the folder
afterwards: the half-moved part and the staging folder are gone, the older part is back under its own name, the player's other
mod is untouched. Data home and HOME are scratch folders too. A second run with nothing left over changes nothing.

Usage:  python3 tools/launcher_mods_recover_check.py [path/to/GTASALauncher]
Exit code 0 when everything holds (SA_KEEP_SCRATCH=1 keeps the scratch folder after a failure).
"""
import json
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import gamectl  # noqa: E402  Checks: the ok / FAIL lines
import launcher_hits as lh  # noqa: E402


def main():
    exe = lh.launcher_exe()
    if not pathlib.Path(exe).is_file():
        print("no launcher at", exe, "(python3 tools/build.py --launcher)")
        return 2
    check = gamectl.Checks()
    work = pathlib.Path(tempfile.mkdtemp(prefix="sa_mods_recover_"))
    mods = work / "mods"

    def leave(rel, data):  # a file a killed install left (made-up bytes)
        (mods / rel).parent.mkdir(parents=True, exist_ok=True)
        (mods / rel).write_bytes(data)

    def start(name):  # the launcher, hidden, on the Mods page
        env = lh.scratch_env(str(work / "env"), SA_MODS_DIR=str(mods))
        cmd = [exe, "--screenshot", str(work / (name + ".png")), "--screen", "mods", "--wait", "6", "--size", "1100x700"]
        r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=180, cwd=work)
        check(r.returncode == 0, f"{name}: the launcher ran ({r.returncode}) {r.stderr.strip()[:160]}")

    leave("Old Car/old.dff", b"mine")
    leave(".replaced-Proper Fixes/fix.dff", b"older")
    leave("Proper Vehicles Retex/half.dff", b"half")
    leave(".staging/x/y.dff", b"staged")
    leave(".install-journal.json", json.dumps({"made": ["Proper Vehicles Retex"], "old": [["Proper Fixes", ".replaced-Proper Fixes"]]}).encode())
    try:
        start("start")
        names = sorted(p.name for p in mods.iterdir())
        check(not (mods / ".staging").exists() and not (mods / ".install-journal.json").exists(), "the staging folder and the journal are gone")
        check(not (mods / "Proper Vehicles Retex").exists(), "the half-moved part is removed")
        fix = mods / "Proper Fixes" / "fix.dff"
        check(fix.is_file() and fix.read_bytes() == b"older" and not (mods / ".replaced-Proper Fixes").exists(), "the older part is back under its own name")
        check((mods / "Old Car" / "old.dff").is_file(), "the player's other mod is untouched")
        start("again")
        check(sorted(p.name for p in mods.iterdir()) == names, "a second start with nothing left over changes nothing")
    finally:
        if check.fails and os.environ.get("SA_KEEP_SCRATCH"):
            print("scratch kept:", work)
        else:
            shutil.rmtree(work, ignore_errors=True)
    print("all passed" if not check.fails else f"{len(check.fails)} FAILED")
    return 1 if check.fails else 0


if __name__ == "__main__":
    sys.exit(main())
