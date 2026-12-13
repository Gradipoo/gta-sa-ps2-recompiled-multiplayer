#!/usr/bin/env python3
""".7z and .rar installs on a nearly full disk, and archives with names in other alphabets: tools/mods.py, the launcher's C++ installer
(tests/mods_native) and the game's own archive reader (tests/mods_crash/archive_cli.cpp).

On a Mac the mods folder is on a small disk image (120 MB, made here, never shown), so the disk really fills up:
  - an archive that says it needs more than there is: refused as "not enough disk space" before anything is written
  - one that no tool can list and that fills the disk while it is unpacked: the same answer, nothing left behind
  - one that waits in the inbox because no unpacker is there, and does not fit: refused, no half copy in the inbox
  - a small one installs there, also when the system's temp folder cannot be used (everything is unpacked beside the mods folder)
each as a file and from the inbox. Elsewhere only the names are checked.

    python3 tools/mods_space_check.py [--mods FILE] [--tree DIR]     (an older mods.py / source tree, to see it fail)
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import gamectl  # noqa: E402  Checks: the ok / FAIL lines
import headless  # noqa: E402
import mods_parity_check  # noqa: E402

NAMES = "Машина 車"  # Cyrillic and Japanese


def seven_zip(path, files, work):
    """A .7z of {rel: bytes} made with the system's bsdtar."""
    src = tempfile.mkdtemp(dir=work)
    for rel, data in files.items():
        os.makedirs(os.path.dirname(os.path.join(src, rel)), exist_ok=True)
        with open(os.path.join(src, rel), "wb") as f:
            f.write(data)
    tar = shutil.which("bsdtar") or "/usr/bin/tar"
    subprocess.check_call([tar, "-c", "--format", "7zip", "-f", path, "-C", src, *sorted({r.split("/")[0] for r in files})],
                          env=dict(os.environ, LC_ALL="en_US.UTF-8" if sys.platform == "darwin" else "C.UTF-8"))
    shutil.rmtree(src)


def answers(out):
    """(code of the error or "", message) of either installer's output."""
    for line in reversed(out.splitlines()):
        line = line[4:] if line.startswith("@sa ") else line
        if line.startswith("{") and ('"error"' in line or '"result"' in line):
            j = json.loads(line)
            return j.get("error", ""), j.get("message", "")
    return "?", out[-300:]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--mods", default=os.path.join(HERE, "mods.py"))
    ap.add_argument("--tree", default=ROOT)
    a = ap.parse_args()
    if os.name == "nt" or not headless.compiler():
        print("SKIP: needs a Mac or Linux with a C++ compiler")
        return 77
    check = gamectl.Checks()
    work = os.path.realpath(tempfile.mkdtemp(prefix="sa-mods-space-"))
    disk = os.path.join(work, "disk")
    os.makedirs(disk)
    attached = False
    try:
        mods_parity_check.ROOT = os.path.abspath(a.tree)
        native = mods_parity_check.build(os.path.join(work, "native"))
        reader = os.path.join(work, "archive_cli")
        subprocess.check_call([headless.compiler(), "-std=c++20", "-O1", "-Wno-deprecated-declarations", "-I", os.path.join(a.tree, "src"),
                               os.path.join(ROOT, "tests", "mods_crash", "archive_cli.cpp"), os.path.join(a.tree, "src/game/sa_modmgr_archive.cpp"),
                               os.path.join(a.tree, "src/game/sa_mod_install.cpp"), os.path.join(a.tree, "src/util/unarc.cpp"),
                               *([] if sys.platform == "darwin" else ["-ldl", "-lpthread"]), "-o", reader])
        small, big, dense, odd = (os.path.join(work, n) for n in ("Small.7z", "Big.7z", "Dense.7z", "Odd.7z"))
        seven_zip(small, {NAMES + "/models/" + NAMES + ".dff": b"d" * 1000, NAMES + "/b.txd": b"t"}, work)
        seven_zip(big, {"Big/big%d.txd" % i: b"\0" * (50 << 20) for i in range(4)}, work)
        seven_zip(dense, {"Dense/d%d.txd" % i: os.urandom(1 << 20) * 50 for i in range(4)}, work)  # zeros alone are refused as a bomb
        with open(odd, "wb") as f:  # nothing can list it; the made-up unpacker below "unpacks" it until the disk is full
            f.write(b"7z\xbc\xaf\x27\x1c" + b"?" * 1000)
        heavy = os.path.join(work, "Heavy.7z")
        with open(heavy, "wb") as f:
            f.write(b"7z\xbc\xaf\x27\x1c")
            f.truncate(150 << 20)
        tools = os.path.join(work, "bin")
        os.makedirs(tools)
        with open(os.path.join(tools, "unar"), "w") as f:
            f.write('#!/bin/sh\nwhile [ $# -gt 2 ]; do shift; done\n[ "${2##*/}" = Odd.7z ] || exit 1\ndd if=/dev/zero of="$1/fill.txd" bs=1048576 count=300 2>/dev/null\n')
        os.chmod(os.path.join(tools, "unar"), 0o755)

        def run(which, home, args, **env):
            root = os.path.join(home, "mods")
            env = dict(os.environ, PATH=tools + os.pathsep + os.environ["PATH"], **env)
            cmd = [sys.executable, "-I", os.path.abspath(a.mods), "--progress", "json", *args] if which == "python" else [native, root, *args]
            env["SA_MODS_DIR"] = root
            return answers(subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT).stdout.decode("utf-8", "replace"))

        def content(home):
            """Every file of a mod below mods/ (not what the installers write themselves)."""
            return sorted(os.path.basename(f) for d, _, fs in os.walk(os.path.join(home, "mods")) for f in fs
                          if f.endswith((".dff", ".txd")) and ".installed" not in d)

        if sys.platform == "darwin":
            image = os.path.join(work, "disk.dmg")
            subprocess.check_call(["hdiutil", "create", "-quiet", "-size", "120m", "-fs", "HFS+", "-volname", "samods", image])
            subprocess.check_call(["hdiutil", "attach", "-quiet", "-nobrowse", "-mountpoint", disk, image])
            attached = True
        for which in ("python", "native"):
            for inbox in (False, True):
                label = which + (", inbox" if inbox else "")

                def install(archive, **env):
                    home = os.path.join(disk, "home")
                    shutil.rmtree(home, ignore_errors=True)
                    os.makedirs(os.path.join(home, "mods", "_install"))
                    if inbox:
                        shutil.copy(archive, os.path.join(home, "mods", "_install"))
                    return home, run(which, home, ["install-inbox"] if inbox else ["install", archive], **env)

                if attached:
                    home, (code, message) = install(big)
                    check(code == "no_space" and not content(home), "%s: an archive of 200 MB on a disk of 120 MB is refused as a full disk (%s: %s)" % (label, code, message[:90]))
                    home, (code, message) = install(odd)
                    check(code == "no_space" and not content(home) and not os.path.exists(os.path.join(home, "mods", ".staging")),
                          "%s: a disk that fills up while it is unpacked is said so, nothing is left (%s: %s)" % (label, code, message[:90]))
                    if not inbox:
                        home, (code, message) = install(heavy, SA_MODS_EXTERNAL="0")
                        waits = os.listdir(os.path.join(home, "mods", "_install"))
                        check(code in ("no_space", "mod_bad_archive") and not waits, "%s: an archive no unpacker is there for leaves no half copy in the inbox (%s: %s %s)" % (
                            label, code, message[:60], waits))
                    if which == "native" and not inbox:
                        home, (code, message) = install(dense, SA_MODS_EXTERNAL="0")
                        check(code == "no_space" and not content(home), "%s: the built-in reader refuses what does not fit (%s: %s)" % (label, code, message[:60]))
                home, (code, message) = install(small, TMPDIR=os.path.join(work, "no such folder"))
                check(not code and content(home) == ["b.txd", NAMES + ".dff"], "%s: names in other alphabets, no temp folder of the system (%s %s)" % (label, code, content(home) or message[:200]))
        where = os.path.join(disk, "out")
        shutil.rmtree(os.path.join(disk, "home"), ignore_errors=True)
        for archive, good in ((small, "ok"), (big, "not enough disk space")):
            if archive == big and not attached:
                continue
            shutil.rmtree(where, ignore_errors=True)
            os.makedirs(where)
            r = subprocess.run([reader, archive, where], stdout=subprocess.PIPE, env=dict(os.environ, LC_ALL="C"))
            said = r.stdout.decode("utf-8", "replace").strip()
            if r.returncode == 77:
                print("SKIP the game's reader: " + said)
                break
            names = sorted(f for _, _, fs in os.walk(where) for f in fs)
            check(said.startswith(good) and (archive == big or names == ["b.txd", NAMES + ".dff"]), "the game's reader, %s: %s %s" % (os.path.basename(archive), said[:110], names if archive == small else ""))
    finally:
        if attached:
            subprocess.call(["hdiutil", "detach", "-quiet", "-force", disk])
        shutil.rmtree(work, ignore_errors=True)
    print("all passed" if not check.fails else "%d FAILED" % len(check.fails))
    return 1 if check.fails else 0


if __name__ == "__main__":
    sys.exit(main())
