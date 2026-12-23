#!/usr/bin/env python3
"""Does an install survive being stopped anywhere? Both mod installers (tools/mods.py, and the phones' C++ one through
tests/mods_native) update a small made-up pack in a scratch mods folder and are stopped at EVERY change they make to a file, one run
per change: the process is killed, the change fails once ("permission denied", as with a virus scanner), or Cancel arrives there.
Then `cleanup` runs, as the launcher does, and the folder must hold either all the older parts or all the new ones, and always the
player's other mods; when the installer had said "installed", the new ones. Older parts are never lost (back in place, in
mods-removed, or hidden in the mods folder). The clean-up itself is killed at every step too.
Also: a folder above the mods folder that cannot be written, a journal that cannot be deleted, remove-pack without a name.

    python3 tools/mods_crash_check.py [--only python|native] [--mods FILE] [--tree DIR]

--mods, --tree: the mods.py / the source tree to test instead of this one's (to see an older version fail). Synthetic files only.
"""
import argparse
import importlib.util
import io
import json
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import gamectl  # noqa: E402  Checks: the ok / FAIL lines
import headless  # noqa: E402

PACK = ["--pack-id", "demo", "--pack-name", "Demo", "--leave-off", "Fresh", "--priority", "Beta=70"]
PARTS = {"1": ("Alpha", "Beta", "Gone"), "2": ("Alpha", "Beta", "Fresh")}
MINE = {"Old Car/old.dff": b"mine", "Мой мод/車.dff": b"mine too"}
JOURNAL = ".install-journal.json"


def demo_zip(path, version):
    with zipfile.ZipFile(path, "w") as z:
        for part in PARTS[version]:
            z.writestr("modloader/%s/a.dff" % part, part + version)
            z.writestr("modloader/%s/b.txd" % part, "t" + version)


def held(root):
    """{part: version} of the pack's parts in the mods folder; a half one counts as "half"."""
    out = {}
    for part in sorted(set(PARTS["1"] + PARTS["2"])):
        d = os.path.join(root, part)
        if os.path.isdir(d):
            try:
                a, b = (open(os.path.join(d, n)).read()[-1] for n in ("a.dff", "b.txd"))
                out[part] = a if a == b else "half"
            except OSError:
                out[part] = "half"
    return out


OLD = {p: "1" for p in PARTS["1"]}
NEW = {p: "2" for p in PARTS["2"]}


def older_kept(home):
    """Every part of version 1 is somewhere: in place, in mods-removed or set aside in the mods folder."""
    found = set()
    for base, part_of in ((os.path.join(home, "mods"), lambda n: n[len(".replaced-"):] if n.startswith(".replaced-") else n),
                          (os.path.join(home, "mods-removed"), lambda n: n.split("-")[0])):
        for n in os.listdir(base) if os.path.isdir(base) else []:
            f = os.path.join(base, n, "a.dff")
            if os.path.isfile(f) and open(f).read()[-1] == "1" and os.path.isfile(os.path.join(base, n, "b.txd")):
                found.add(part_of(n).split("-")[0])
    return found >= set(PARTS["1"])


def mine_kept(root):
    return all(os.path.isfile(os.path.join(root, r)) and open(os.path.join(root, r), "rb").read() == d for r, d in MINE.items())


class Python:
    """tools/mods.py, loaded once; each command runs in a forked child whose file changes are counted by an audit hook."""
    hows = ("kill", "fail", "cancel")

    def __init__(self, mods_py):
        sys.path.insert(0, os.path.dirname(mods_py))
        spec = importlib.util.spec_from_file_location("mods_under_test", mods_py)
        self.mods = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(self.mods)

    def run(self, home, args, how="", at=0, mark="", sticky=None):
        """(exit code or None when killed, said it is installed). sticky(event, path) -> that change always fails."""
        out = mark + ".out"
        pid = os.fork()
        if pid == 0:
            count = [0]

            def hook(event, a):
                if event == "open":
                    path = a[0] if a and isinstance(a[2], int) and a[2] & (os.O_WRONLY | os.O_RDWR) else None
                elif event in ("os.rename", "os.remove", "os.mkdir", "os.rmdir", "shutil.move", "shutil.rmtree"):
                    path = a[0]
                else:
                    return
                if not isinstance(path, str) or home not in path:
                    return
                if sticky and sticky(event, path):
                    raise PermissionError(13, "permission denied", path)
                count[0] += 1
                if not how or count[0] != at:
                    return
                os.close(os.open(mark, os.O_CREAT | os.O_WRONLY))
                if how == "kill":
                    os._exit(9)
                if how == "cancel":
                    os.kill(os.getpid(), signal.SIGTERM)
                else:
                    raise PermissionError(13, "permission denied", path)
            code = 1
            try:
                fd = os.open(out, os.O_CREAT | os.O_WRONLY | os.O_TRUNC)
                os.dup2(fd, 1)
                os.dup2(fd, 2)
                sys.stdout = sys.stderr = io.TextIOWrapper(os.fdopen(os.dup(1), "wb", 0), encoding="utf-8", write_through=True)
                os.environ["SA_MODS_DIR"] = os.path.join(home, "mods")
                sys.argv = ["mods.py", "--progress", "json"] + args
                sys.addaudithook(hook)
                self.mods.main()
                code = 0
            except SystemExit as e:
                code = e.code if isinstance(e.code, int) else 1
            except BaseException:
                import traceback
                traceback.print_exc()
            finally:
                os._exit(code)
        status = os.waitpid(pid, 0)[1]
        text = open(out, encoding="utf-8", errors="replace").read()
        return os.WEXITSTATUS(status), '"result": "ok"' in text, text


class Native:
    """launcher/model/mods_native.cpp + src/core/mods/mod_install.cpp as a command line, with tests/mods_crash/step_hook.c loaded."""
    hows = ("kill", "fail")

    def __init__(self, tree, work):
        import mods_parity_check
        mods_parity_check.ROOT = tree
        self.exe = mods_parity_check.build(work)
        mac = sys.platform == "darwin"
        self.hook = os.path.join(work, "step_hook" + (".dylib" if mac else ".so"))
        self.var = "DYLD_INSERT_LIBRARIES" if mac else "LD_PRELOAD"
        cc = os.environ.get("CC") or shutil.which("cc") or shutil.which("clang") or shutil.which("gcc")
        subprocess.check_call([cc, *(["-dynamiclib"] if mac else ["-shared", "-fPIC"]), "-o", self.hook,
                               os.path.join(ROOT, "tests", "mods_crash", "step_hook.c"), *([] if mac else ["-ldl"])])

    def run(self, home, args, how="", at=0, mark="", sticky=None):
        env = dict(os.environ, SA_MODS_EXTERNAL="0")
        if how:
            env.update({self.var: self.hook, "STEP_UNDER": home, "STEP_AT": str(at), "STEP_HOW": how, "STEP_MARK": mark})
        r = subprocess.run([self.exe, os.path.join(home, "mods"), *args], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        text = r.stdout.decode("utf-8", "replace")
        return r.returncode, '"result": "ok"' in text, text


def sweep(check, tool, name, tmp):
    zips = {}
    for v in PARTS:
        zips[v] = os.path.join(tmp, "Demo v%s.zip" % v)
        demo_zip(zips[v], v)
    ready = os.path.join(tmp, name + "-ready")
    for rel, data in MINE.items():
        p = os.path.join(ready, "mods", rel)
        os.makedirs(os.path.dirname(p))
        open(p, "wb").write(data)
    code, ok, text = tool.run(ready, ["install", zips["1"]] + PACK, mark=os.path.join(tmp, "m"))
    check(ok and held(os.path.join(ready, "mods")) == OLD, "%s: version 1 of the pack installs" % name + ("" if ok else ": " + text[-300:]))

    def fresh():
        home = os.path.join(tmp, "home")
        shutil.rmtree(home, ignore_errors=True)
        shutil.copytree(ready, home)
        return home

    def judge(home, said_ok):
        """What is wrong with the folder after the clean-up, or ""."""
        root = os.path.join(home, "mods")
        now = held(root)
        if now not in (OLD, NEW):
            return "neither all old nor all new parts: %s" % now
        if said_ok and now != NEW:
            return "said installed, but the new parts are gone"
        if not mine_kept(root):
            return "another mod is gone"
        if not older_kept(home):
            return "an older part is lost"
        left = [n for n in os.listdir(root) if n in (JOURNAL, ".staging")]
        return "left behind: %s" % left if left else ""

    middle = []  # (steps that matter) for the second sweep
    for how in tool.hows:
        bad, at, olds, news = [], 0, 0, 0
        while True:
            at += 1
            home, mark = fresh(), os.path.join(tmp, "mark")
            if os.path.exists(mark):
                os.remove(mark)
            _, ok, _ = tool.run(home, ["install", zips["2"]] + PACK, how, at, mark)
            if not os.path.exists(mark):
                break
            if how == "kill" and any(n == JOURNAL or n.startswith(".replaced-") for n in os.listdir(os.path.join(home, "mods"))):
                middle.append(at)
            for _ in range(2):  # the second clean-up must find nothing to change
                tool.run(home, ["cleanup"], mark=mark)
                wrong = judge(home, ok)
                if wrong:
                    bad.append("step %d: %s" % (at, wrong))
                    break
            olds, news = olds + (held(os.path.join(home, "mods")) == OLD), news + (held(os.path.join(home, "mods")) == NEW)
        check(not bad and at > 10, "%s, %s at each of %d steps: always all old (%d) or all new (%d) parts, other mods untouched%s" % (
            name, {"kill": "killed", "fail": "one failed change", "cancel": "Cancel"}[how], at - 1, olds, news,
            "" if not bad else "\n       %d wrong, e.g. %s" % (len(bad), "; ".join(bad[:3]))))

    bad, runs = [], 0
    for at in middle:  # killed in the install, then killed in the clean-up, then cleaned up
        stop = 0
        while True:
            stop += 1
            home, mark = fresh(), os.path.join(tmp, "mark")
            tool.run(home, ["install", zips["2"]] + PACK, "kill", at, mark)
            os.remove(mark)
            tool.run(home, ["cleanup"], "kill", stop, mark)
            if not os.path.exists(mark):
                break
            tool.run(home, ["cleanup"], mark=mark)
            runs += 1
            wrong = judge(home, False)
            if wrong:
                bad.append("install step %d, clean-up step %d: %s" % (at, stop, wrong))
    check(not bad and runs > 10, "%s, the clean-up killed at each of its steps (%d runs)%s" % (
        name, runs, "" if not bad else "\n       %d wrong, e.g. %s" % (len(bad), "; ".join(bad[:3]))))

    # the folder above the mods folder cannot be written (a mods folder at a drive's root)
    for update in (False, True):
        home = fresh()
        root = os.path.join(home, "mods")
        shutil.rmtree(os.path.join(home, "mods-removed"), ignore_errors=True)
        if not update:
            for p in PARTS["1"]:
                shutil.rmtree(os.path.join(root, p))
        os.chmod(home, 0o555)
        try:
            _, ok, text = tool.run(home, ["install", zips["2"]] + PACK, mark=os.path.join(tmp, "m"))
            tool.run(home, ["cleanup"], mark=os.path.join(tmp, "m"))
            now = held(root)
            check(ok and now == NEW and mine_kept(root) and (not update or older_kept(home)),
                  "%s: a mods folder in a folder that cannot be written: %s works and stays (%s, %s)" % (name, "an update" if update else "an install", ok, now))
            if update:
                check("could not be moved" in text, "%s: ...and the answer says where the older version is" % name)
                # the player removes the pack by hand: the older version must not come back by itself
                for p in NEW:
                    shutil.rmtree(os.path.join(root, p), ignore_errors=True)
                tool.run(home, ["cleanup"], mark=os.path.join(tmp, "m"))
                check(held(root) == {}, "%s: ...and a removed pack's older version never comes back by itself" % name)
        finally:
            os.chmod(home, 0o755)
        if not update:
            check(not os.path.exists(os.path.join(home, "mods-removed")), "%s: no empty mods-removed folder is made" % name)

    if isinstance(tool, Python):  # the journal cannot be deleted at all
        home = fresh()
        root = os.path.join(home, "mods")
        _, ok, _ = tool.run(home, ["install", zips["2"]] + PACK, mark=os.path.join(tmp, "m"),
                            sticky=lambda event, path: event == "os.remove" and path.endswith(JOURNAL))
        tool.run(home, ["cleanup"], mark=os.path.join(tmp, "m"))
        check(ok and held(root) == NEW, "%s: a journal that cannot be deleted undoes nothing later (%s)" % (name, held(root)))

    home = fresh()
    root = os.path.join(home, "mods")
    for key in ("", "  "):
        code, ok, text = tool.run(home, ["remove-pack", key], mark=os.path.join(tmp, "m"))
        check(code != 0 and not ok and mine_kept(root) and held(root) == OLD, "%s: remove-pack %r is refused and removes nothing" % (name, key))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--only", choices=("python", "native"))
    ap.add_argument("--mods", default=os.path.join(HERE, "mods.py"))
    ap.add_argument("--tree", default=ROOT)
    a = ap.parse_args()
    if not hasattr(os, "fork"):
        print("SKIP: needs fork (macOS, Linux)")
        return 77
    check = gamectl.Checks()
    with tempfile.TemporaryDirectory(prefix="sa-mods-crash-") as tmp:
        tmp = os.path.realpath(tmp)
        if a.only != "native":
            sweep(check, Python(os.path.abspath(a.mods)), "python", tmp)
        if a.only != "python":
            if not headless.compiler():
                print("SKIP: no C++ compiler")
                return 77
            sweep(check, Native(os.path.abspath(a.tree), tmp), "native", tmp)
    print("all passed" if not check.fails else "%d FAILED" % len(check.fails))
    return 1 if check.fails else 0


if __name__ == "__main__":
    sys.exit(main())
