#!/usr/bin/env python3
"""The launcher's Update inside an AppImage, on scratch folders (no AppImage, no game, no network): the copy of the source in
the data home keeps what an update wrote, a newer image replaces it, an older one does not, the rebuild sees what changed, and
a failed build of the new launcher puts the old source back.

    python3 tools/appimage_update_check.py
"""
import json
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
os.environ["SA_SYNC_INCREMENTAL"] = "1"
import sa_paths  # noqa: E402
import source_times  # noqa: E402

fails = []


def check(ok, what):
    print(("ok   " if ok else "FAIL ") + what)
    if not ok:
        fails.append(what)


def put_scratch(root, rel, text):
    path = os.path.join(root, rel)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def scratch_text(root, rel):
    try:
        with open(os.path.join(root, rel)) as f:
            return f.read()
    except OSError:
        return None


def image(tmp, name, version, files):
    root = os.path.join(tmp, name)
    for rel, text in dict(files, VERSION=version + "\n", **{".sa-appimage-id": name}).items():
        put_scratch(root, rel, text)
    return root


def sync(src, dest):
    sa_paths.sync_source(src, dest, log=lambda line: None)


with tempfile.TemporaryDirectory() as tmp:
    old = image(tmp, "old", "0.1.2", {"src/a.cpp": "old a", "src/gone.cpp": "gone"})
    newer = image(tmp, "newer", "0.1.4", {"src/a.cpp": "image a"})
    dest = os.path.join(tmp, "home", "source")
    sync(old, dest)
    check(scratch_text(dest, "src/a.cpp") == "old a", "the first start copies the image's source")

    # an update: VERSION and a file change, a file is added
    put_scratch(dest, "VERSION", "0.1.3\n")
    put_scratch(dest, "src/a.cpp", "updated a")
    put_scratch(dest, "src/added.cpp", "added")
    put_scratch(dest, "GTASALauncher", "built")
    sync(old, dest)
    check(scratch_text(dest, "src/a.cpp") == "updated a" and scratch_text(dest, "VERSION") == "0.1.3\n", "the next start keeps the update")

    other_old = image(tmp, "other-old", "0.1.2", {"src/a.cpp": "other a"})
    sync(other_old, dest)
    check(scratch_text(dest, "src/a.cpp") == "updated a", "another image of an older version does not go over it")

    sync(old, dest)
    sync(newer, dest)
    check(scratch_text(dest, "src/a.cpp") == "image a" and scratch_text(dest, "VERSION") == "0.1.4\n", "a newer image replaces it")
    check(scratch_text(dest, "src/added.cpp") is None and scratch_text(dest, "src/gone.cpp") is None, "and removes what it no longer has")
    check(scratch_text(dest, "GTASALauncher") == "built", "files of no source folder stay")

    # dates: the tarball dates every file in the past, so a changed file must get today's
    build = os.path.join(tmp, "home")
    root = os.path.join(tmp, "tree")
    put_scratch(root, "VERSION", "0.1.3\n")
    put_scratch(root, "src/a.cpp", "x")
    check(source_times.date_files(root, build, log=lambda line: None) is None, "no dates are touched before the first update")
    os.makedirs(root + ".prev")
    os.utime(os.path.join(root, "src", "a.cpp"), (1000000, 1000000))
    put_scratch(build, "release/.ninja_log", "# ninja log v5\n")
    source_times.date_files(root, build, log=lambda line: None)
    check(os.path.getmtime(os.path.join(root, "src", "a.cpp")) > 1000000, "after an update a file not known to be the same counts as changed")

    # the hand-off: the new launcher does not build
    inst, prev = os.path.join(tmp, "inst"), os.path.join(tmp, "inst.prev")
    put_scratch(inst, "VERSION", "new\n")
    put_scratch(prev, "VERSION", "old\n")
    put_scratch(prev, ".sa-update-journal.json", json.dumps({"parked": ["VERSION"], "installed": ["VERSION"], "from": "0.1.2"}))
    r = subprocess.run([sys.executable, os.path.join(HERE, "update_handoff.py"), "--root", inst, "--exe", os.path.join(inst, "GTASALauncher"),
                        "--fallback", os.path.join(tmp, "nothing"), "--no-launch", "--build-cmd", "false"], capture_output=True)
    check(r.returncode == 1 and scratch_text(inst, "VERSION") == "old\n", "a failed build puts the previous source back")

print("[appimage-update] %s" % ("PASS" if not fails else "FAIL (%d)" % len(fails)))
sys.exit(bool(fails))
