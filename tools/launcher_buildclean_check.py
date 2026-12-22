#!/usr/bin/env python3
"""The launcher's "Delete build files" deletes only the compiler's build folders in the build folder
(launcher/model/build_clean.cpp; docs/LAUNCHER.md "Delete build files").

Builds a small fake build folder in a temporary place and runs the launcher's `--clean-build DIR [--dry-run]` command (no window):

  * the plan names release and pgo-gen and counts their bytes; --dry-run deletes nothing
  * the run deletes those two and nothing else: the game (sa, build_info.json, sa.ini), the launcher's build folder, build-tools, logs,
    captures, mods, saves, the disc image and a file with a look-alike name (release.log, release_final/) are all still there
  * a `release` that is a link to a folder elsewhere is refused: the target keeps every file, and the link is not followed
  * a link inside `release` pointing outside is removed as a link: its target keeps every file
  * what a stopped delete left (release.deleting) goes with the next one
  * Windows: with a file of `release` open in another program nothing is deleted, the answer says "in_use", and it works once the file is closed
  * a build folder with nothing to delete is a clean no-op

Usage:  python3 tools/launcher_buildclean_check.py [path/to/GTASALauncher]
Exit code 0 when everything holds. Only a temporary folder is touched; no game data is used.
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
failures = []


def check(ok, what):
    print(("ok    " if ok else "FAIL  ") + what)
    if not ok:
        failures.append(what)


def put_file(path, size=10):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(b"x" * size)


def clean_build(launcher, build, dry=False):
    cmd = [launcher, "--clean-build", build] + (["--dry-run"] if dry else [])
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=120)
    line = [x for x in r.stdout.splitlines() if x.startswith("{")]
    return (json.loads(line[-1]) if line else {}), r.returncode


def make_build(base):
    b = os.path.join(base, "build")
    for f in ("sa", "build_info.json", "sa.ini", "launcher/GTASALauncher", "build-tools/clang", "logs/run.log", "captures/a.png",
              "mods/m/file.txt", "saves/card.ps2", "sa_usa_v103.iso", "release.log", "release_final/keep.txt", "pgo/profile.profdata"):
        put_file(os.path.join(b, f))
    put_file(os.path.join(b, "release", "CMakeCache.txt"), 1000)
    put_file(os.path.join(b, "release", "src", "a.o"), 5000)
    put_file(os.path.join(b, "release", "lto-cache", "x", "y.o"), 4000)
    put_file(os.path.join(b, "pgo-gen", "z.o"), 2000)
    return b


def main():
    launcher = next((a for a in sys.argv[1:] if not a.startswith("--")), None)
    if not launcher:
        for cand in (os.path.join(ROOT, "GTASALauncher.app", "Contents", "MacOS", "GTASALauncher"), os.path.join(ROOT, "GTASALauncher"),
                     os.path.join(ROOT, "GTASALauncher.exe")):
            if os.path.exists(cand):
                launcher = cand
                break
    if not launcher or not os.path.exists(launcher):
        print("no launcher binary: give its path (python3 tools/build.py --launcher builds it)")
        return 2
    tmp = tempfile.mkdtemp(prefix="buildclean_")
    try:
        b = make_build(os.path.join(tmp, "a"))
        keep = sorted(os.path.relpath(os.path.join(d, f), b) for d, _, fs in os.walk(b) for f in fs
                      if not os.path.relpath(os.path.join(d, f), b).split(os.sep)[0] in ("release", "pgo-gen"))
        r, _ = clean_build(launcher, b, dry=True)
        check(sorted(r.get("folders", [])) == ["pgo-gen", "release"] and r.get("bytes") == 12000, "the plan names both folders and counts 12000 bytes (%s)" % r)
        check(os.path.isfile(os.path.join(b, "release", "CMakeCache.txt")), "--dry-run deletes nothing")
        r, code = clean_build(launcher, b)
        check(code == 0 and r.get("ok") and r.get("freed") == 12000, "the run succeeds and says what it freed (%s)" % r)
        check(not os.path.exists(os.path.join(b, "release")) and not os.path.exists(os.path.join(b, "pgo-gen")), "release and pgo-gen are gone")
        left = sorted(os.path.relpath(os.path.join(d, f), b) for d, _, fs in os.walk(b) for f in fs)
        check(left == keep, "everything else is still there (%d files)" % len(left))
        r, code = clean_build(launcher, b)
        check(code == 0 and r.get("folders") == [] and r.get("freed") == 0, "a second run has nothing to do (%s)" % r)

        put_file(os.path.join(b, "release.deleting", "src", "a.o"), 700)
        put_file(os.path.join(b, "release", "CMakeCache.txt"), 100)
        r, code = clean_build(launcher, b)
        check(code == 0 and r.get("freed") == 800 and not os.path.exists(os.path.join(b, "release.deleting")) and not os.path.exists(os.path.join(b, "release")),
              "the rest of a stopped delete goes too (%s)" % r)

        if os.name == "nt":
            b4 = make_build(os.path.join(tmp, "d"))
            files = lambda: sorted(os.path.relpath(os.path.join(d, f), b4) for d, _, fs in os.walk(b4) for f in fs)
            before = files()
            with open(os.path.join(b4, "release", "src", "a.o"), "rb"):
                r, code = clean_build(launcher, b4)
            check(code == 1 and r.get("in_use") and r.get("freed") == 0 and r.get("error"), "a file held open: refused, in_use, a reason (%s)" % r)
            check(files() == before, "a file held open: nothing was deleted or renamed")
            r, code = clean_build(launcher, b4)
            check(code == 0 and r.get("freed") == 12000, "once it is closed the delete works (%s)" % r)

        def link(target, name):
            if os.name == "nt":  # a junction needs no rights
                subprocess.run(["cmd", "/c", "mklink", "/J", name, target], check=True, stdout=subprocess.DEVNULL)
            else:
                os.symlink(target, name)

        # a release that is a link out of the install: refused, never followed
        b2 = make_build(os.path.join(tmp, "b"))
        other = os.path.join(tmp, "other")
        put_file(os.path.join(other, "precious.txt"), 50)
        shutil.rmtree(os.path.join(b2, "release"))
        link(other, os.path.join(b2, "release"))
        r, code = clean_build(launcher, b2)
        check(os.path.isfile(os.path.join(other, "precious.txt")), "a release linked to a folder elsewhere: the target is untouched")
        check(r.get("refused") == "release" and not r.get("folders", ["release"]).count("release"), "that link is refused, not a folder to delete (%s)" % r)
        check(not os.path.exists(os.path.join(b2, "pgo-gen")), "the other real folder still goes")
        # a link inside release pointing out: removed as a link only
        b3 = make_build(os.path.join(tmp, "c"))
        other3 = os.path.join(tmp, "other3")
        put_file(os.path.join(other3, "precious.txt"), 50)
        link(other3, os.path.join(b3, "release", "src", "outside"))
        r, code = clean_build(launcher, b3)
        check(code == 0 and os.path.isfile(os.path.join(other3, "precious.txt")) and not os.path.exists(os.path.join(b3, "release")),
              "a link inside release is removed as a link, its target keeps its file")
        empty = os.path.join(tmp, "empty")
        os.makedirs(empty)
        r, code = clean_build(launcher, empty)
        check(code == 0 and r.get("folders") == [], "a folder with nothing to delete is a no-op")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("\n%s" % ("all ok" if not failures else "%d FAILED" % len(failures)))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
