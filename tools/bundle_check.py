#!/usr/bin/env python3
"""That a package made by tools/package_bundle.py sets itself up without the network, and that nothing else changed.

    python3 tools/bundle_check.py                          the rules, on made-up files (seconds)
    python3 tools/bundle_check.py --package FILE.zip        also this computer's package (macOS or Linux): unpacked into a scratch
                                                           folder, then its launcher, the shader compilers, FFmpeg and the recompiler
                                                           are built with every proxy closed, a git that fails and no CMake or
                                                           Ninja on PATH (minutes; needs no disc). --keep leaves the folder.
"""
import argparse
import contextlib
import io
import json
import os
import pathlib
import shutil
import subprocess
import sys
import tarfile
import tempfile
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bundled  # noqa: E402
import deps  # noqa: E402
import package_bundle as pb  # noqa: E402
import toolchain as tc  # noqa: E402

failures = []


def check(ok, what):
    print(("ok   " if ok else "FAIL ") + what)
    if not ok:
        failures.append(what)


def quiet(fn, *args, **kw):
    with contextlib.redirect_stdout(io.StringIO()) as out:
        got = fn(*args, **kw)
    return got, out.getvalue()


def put_bytes(path, data):
    path = pathlib.Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


def rules(work):
    """bundled.py with two libraries and a tool, its folders and the declared pins replaced."""
    os.makedirs(work)
    check(not pb.lock_problems(), "tools/bundled_lock.json has today's pins %s" % (pb.lock_problems() or ""))
    old = [("CMakeLists.txt", "-", b"old"), ("sub/run.sh", "x", b"#!/bin/sh\n"), ("link", "l", "sub/run.sh")]
    new = [("CMakeLists.txt", "-", b"new")]
    tool = [("bin/ninja", "x", b"#!/bin/sh\necho 1.13.2\n")]
    special = "http://127.0.0.1:9/ninja-test.zip"
    newer = os.path.join(work, "newer.tar.gz")
    with tarfile.open(newer, "w:gz") as t:  # as GitHub makes it: one folder around everything, with what the lock leaves out
        for name, data in (("B-2/CMakeLists.txt", b"new"), ("B-2/test/a.c", b"not wanted")):
            info = tarfile.TarInfo(name)
            info.size = len(data)
            t.addfile(info, io.BytesIO(data))
    lock = {"items": [
        {"id": "lib-a", "name": "A", "repo": "r", "tag": "1", "url": "http://127.0.0.1:9/a", "drop": None, "tree": pb.entries_hash(old)},
        {"id": "lib-b", "name": "B", "repo": "r", "tag": "1", "url": "http://127.0.0.1:9/b", "drop": "^test/", "tree": pb.entries_hash(old)},
        {"id": "ninja-test", "name": "Ninja", "url": special, "sha256": "0" * 64, "folder": "ninja-test", "drop": None, "tree": pb.entries_hash(tool)}]}
    pins = {"A": "1", "B": "1"}
    bundled.DIR, bundled.LOCK = os.path.join(work, "bundled"), os.path.join(work, "lock.json")
    libs, none, tree = os.path.join(work, "libs"), os.path.join(work, "deps"), os.path.join(work, "tree")
    deps.declared = lambda platform=None, vulkan=False: ([{"name": n, "repo": "r", "tag": t} for n, t in pins.items()], None)

    def save():
        put_bytes(bundled.LOCK, json.dumps(lock).encode())

    def defines():
        return quiet(bundled.library_defines, tree, libs, none)[0]

    def git(there):
        shutil.which = (lambda name, *a, **k: "/git" if name == "git" and there else None if name == "git" else which(name, *a, **k))

    which = shutil.which
    save()
    git(False)
    check(defines() == [] and bundled.tool_item(special) is None, "no bundled/: nothing is passed to CMake and the tools download as before")
    for name, entries in (("lib-a", old), ("lib-b", old), ("ninja-test", tool)):
        put_bytes(os.path.join(bundled.DIR, name + ".tar.xz"), pb.tar_xz(entries))
    put_bytes(os.path.join(bundled.DIR, "contents.json"), b"{}")
    got = defines()
    check(len(got) == 3 and got[-1].endswith("DISCONNECTED=ON"), "every library in bundled/: CMake is told to download nothing")
    folder = got[0].split("=", 1)[1]
    run = os.path.join(folder, "sub", "run.sh")
    check(os.access(run, os.X_OK) and os.path.realpath(os.path.join(folder, "link")) == os.path.realpath(run), "modes and links are kept")
    tc.TOOLS_DIR = os.path.join(work, "tools")
    tc.download_platform = lambda: "test"
    path, text = quiet(tc._download_tool, "Ninja", {"test": (special, "0" * 64, "ninja-test")}, lambda p: (1, 13), (1, 10), ["ninja"])
    check(os.path.isfile(path) and "bundled/ninja-test.tar.xz" in text, "a build tool is unpacked from bundled/, without a request")
    check(os.path.isfile(os.path.join(bundled.DIR, "ninja-test.tar.xz")), "... and stays there for the next build folder")

    put_bytes(os.path.join(tree, "CMakeCache.txt"), ("FETCHCONTENT_SOURCE_DIR_A:PATH=%s\nFETCHCONTENT_SOURCE_DIR_B:PATH=%s\n" % tuple(
        d.split("=", 1)[1] for d in got[:2])).encode())
    check(not bundled.outdated(tree, libs), "a tree set up from bundled/ is current")
    pins["B"], lock["items"][1]["tag"], lock["items"][1]["tree"] = "2", "2", pb.entries_hash(new)
    save()
    check(bundled.outdated(tree, libs), "an update with a newer library: the tree is set up again")
    got, text = quiet(bundled.library_defines, tree, libs, none)
    check("not the pinned" in text and "-DFETCHCONTENT_SOURCE_DIR_B=" in got and got[-1].endswith("=OFF"),
          "the old copy is refused, and without a connection CMake may fetch the new one")
    lock["items"][1]["url"] = "file://" + newer
    save()
    got = defines()
    check(got[-1].endswith("=ON") and open(os.path.join(got[1].split("=", 1)[1], "CMakeLists.txt")).read() == "new",
          "without git the project's own archive serves, checked against the lock")
    put_bytes(os.path.join(bundled.DIR, "lib-a.tar.xz"), pb.tar_xz(old)[:80])
    shutil.rmtree(libs)
    got, text = quiet(bundled.library_defines, os.path.join(work, "no-tree"), libs, none)
    check("lib-a not used" in text and got[-1].endswith("=OFF"), "a damaged archive is not used")
    for evil in ("../out", "/out", "a/../../out"):
        item = {"id": "evil", "tree": ""}
        raw = io.BytesIO()
        with tarfile.open(fileobj=raw, mode="w") as t:
            t.addfile(tarfile.TarInfo(evil))
        ok, _ = quiet(bundled.unpack_checked, item, os.path.join(work, "evil"), lambda: tarfile.open(fileobj=io.BytesIO(raw.getvalue())))
        check(not ok and not os.path.exists(os.path.join(work, "out")), "a path that leaves the folder is refused: " + evil)
    git(True)
    shutil.rmtree(bundled.DIR)
    shutil.rmtree(libs, ignore_errors=True)
    check(defines() == [], "bundled/ deleted by hand: as if it never was")
    git(False)
    shutil.rmtree(tree)
    check(any(d.startswith("-DFETCHCONTENT_SOURCE_DIR_B=" + libs) for d in defines()), "a clone on a computer without git: the project's archive, no bundled/ needed")
    shutil.which = which


# the tree a setup makes first (tools only), then the one after the disc was read; an empty file stands for the recompiled code, so that
# the runtime's libraries and FFmpeg are set up
BUILD = """
import os, sys
sys.path.insert(0, os.path.join(os.getcwd(), "tools"))
import toolchain as tc
env = tc.build_env()
tc.configure(env)
for target in ("ps2_recomp", "ps2_analyzer"):
    if not tc.cmake_build(env, target, "check_%s.log" % target):
        sys.exit(1)
ee = os.path.join(os.environ["SA_HOME"], "stand-in", "ee")
os.makedirs(ee, exist_ok=True)
open(os.path.join(ee, "register_functions.cpp"), "w").close()
tc.configure(env, force=True, defines={"SA_GENERATED_DIR": ee})
if tc.IS_MACOS and not tc.cmake_build(env, "ffmpeg_external", "check_ffmpeg.log"):
    sys.exit(1)
"""


def build_package(path, work):
    source, home, stubs = (os.path.join(work, d) for d in ("source", "home", "stubs"))
    with zipfile.ZipFile(path) as z:
        for i in z.infolist():
            out = z.extract(i, source)
            os.chmod(out, (i.external_attr >> 16) & 0o777 or 0o644)
    calls = os.path.join(work, "git-calls.txt")
    for name, text in (("git", '#!/bin/sh\necho "$@" >> "%s"\nexit 1\n' % calls), ("curl", "#!/bin/sh\nexit 1\n")):
        put_bytes(os.path.join(stubs, name), text.encode())
        os.chmod(os.path.join(stubs, name), 0o755)
    env = {k: v for k, v in os.environ.items() if not k.startswith(("SA_", "PS2X_"))}  # CMAKE_BUILD_PARALLEL_LEVEL limits the jobs
    closed = "http://127.0.0.1:9"
    env.update({k: closed for k in ("http_proxy", "https_proxy", "HTTP_PROXY", "HTTPS_PROXY", "ALL_PROXY", "all_proxy")})
    env.update(PATH=os.pathsep.join([stubs, "/usr/bin", "/bin", "/usr/sbin", "/sbin"]), SA_HOME=home, SA_NO_SLOT="1", SA_CCACHE="0", no_proxy="", NO_PROXY="")
    # a computer without CMake and Ninja: the places toolchain.py looks in are not there
    hide = "import sys, os; sys.argv = sys.argv[1:]; sys.path.insert(0, 'tools'); import toolchain as tc; real = tc._tool_dirs; " \
           "tc._tool_dirs = lambda env: [d for d in real(env) if d.startswith(tc.TOOLS_DIR)]; "

    def run(name, code, *args):
        r = subprocess.run([sys.executable, "-I", "-X", "utf8", "-c", hide + code, "x"] + list(args), cwd=source, env=env, capture_output=True, text=True)
        text = r.stdout + r.stderr
        put_bytes(os.path.join(work, name + ".log"), text.encode())
        check(r.returncode == 0, "%s%s" % (name, "" if r.returncode == 0 else ":\n" + text[-3000:]))
        return text

    text = run("launcher", "import runpy; sys.argv = ['tools/build.py', '--launcher']; runpy.run_path('tools/build.py', run_name='__main__')")
    check("bundled/cmake" in text and "bundled/ninja" in text, "CMake and Ninja came from bundled/")
    text += run("recompiler", "exec(os.environ['CODE'])") if env.update(CODE=BUILD) is None else ""
    check("downloading" not in text.lower(), "nothing said it downloads")
    asked = open(calls).read() if os.path.isfile(calls) else ""
    check("clone" not in asked and "fetch" not in asked, "git was not asked for anything from the network (%s)" % (asked.split("\n")[0] or "never called"))
    fetched = [d for root, dirs, _ in os.walk(home) for d in dirs if d.endswith("-src") and os.path.basename(root) == "_deps"]
    check(not fetched, "CMake downloaded no library %s" % (fetched or ""))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--package", metavar="FILE")
    ap.add_argument("--keep", action="store_true")
    ap.add_argument("--work", help="the scratch folder to make (default: the system's temp)")
    a = ap.parse_args()
    work = a.work or tempfile.mkdtemp(prefix="sa_bundle_")
    os.makedirs(work, exist_ok=True)
    try:
        if a.package:
            build_package(os.path.abspath(a.package), os.path.join(work, "p"))
        rules(os.path.join(work, "rules"))
    finally:
        if not a.keep:
            shutil.rmtree(work, ignore_errors=True)
    print("bundle_check: " + ("%d FAILED" % len(failures) if failures else "ok"))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
