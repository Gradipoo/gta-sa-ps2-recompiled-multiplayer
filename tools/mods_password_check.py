#!/usr/bin/env python3
"""tools/mods.py with archives that have a password: made-up archives (the password is a public word, "liberty"), a scratch mods folder.

    python3 tools/mods_password_check.py

Each archive kind is made with whatever is installed (`zip` for the old ZipCrypto, 7-Zip for AES zips and .7z, also with the file
names hidden) and skipped when nothing here can make it. For each: no password -> the failure mod_password (with the hint when the zip's
comment has one), a wrong one -> mod_password with password_wrong, the right one in SA_MOD_PASSWORD -> installed. The password is
also never found in the output. Nothing outside the scratch folder is written.
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PASSWORD = "liberty"
failures = []


def run(root, source, password=None):
    env = dict(os.environ, SA_MODS_DIR=root, PYTHONUTF8="1", SA_MODS_EXTERNAL="1")
    env.pop("SA_MOD_PASSWORD", None)
    if password is not None:
        env["SA_MOD_PASSWORD"] = password
    p = subprocess.run([sys.executable, "-I", os.path.join(ROOT, "tools", "mods.py"), "--progress", "json", "install", source],
                       capture_output=True, encoding="utf-8", errors="replace", env=env)
    answer = {}
    for line in p.stdout.splitlines():
        if line.startswith("@sa "):
            ev = json.loads(line[4:])
            if "result" in ev or "error" in ev:
                answer = ev
    if password == PASSWORD and PASSWORD in p.stdout + p.stderr:  # (the zip's comment may offer it as a hint: that run has no password)
        failures.append("the output names the password the person typed")
    return answer


def check(name, ok, detail=""):
    print("[mods-password] %-40s %s" % (name, "ok" if ok else "FAILED " + str(detail)))
    if not ok:
        failures.append(name)


def main():
    seven = next((shutil.which(n) for n in ("7zz", "7z", "7za") if shutil.which(n)), None)
    zipper = shutil.which("zip")
    scratch = tempfile.mkdtemp(prefix="mods_password_")
    try:
        src = os.path.join(scratch, "src", "modloader", "Test Mod")
        os.makedirs(src)
        open(os.path.join(src, "readme.txt"), "w").write("hello\n")
        open(os.path.join(src, "a.txd"), "wb").write(os.urandom(4000))
        top = os.path.join(scratch, "src")
        made = {}

        def make(name, argv, comment=None):
            out = os.path.join(scratch, name)
            r = subprocess.run(argv(out), cwd=top, input=comment, capture_output=True, text=True)
            if r.returncode == 0 and os.path.exists(out):
                made[name] = out
            else:
                print("[mods-password] SKIP %s: nothing here can make it" % name)
        if zipper:
            make("zipcrypto.zip", lambda o: [zipper, "-q", "-r", "-P", PASSWORD, "-z", o, "modloader"], "Password: %s\n" % PASSWORD)
        if seven:
            make("aes.zip", lambda o: [seven, "a", "-bso0", "-bsp0", "-tzip", "-mem=AES256", "-p" + PASSWORD, o, "modloader"])
            make("plain-names.7z", lambda o: [seven, "a", "-bso0", "-bsp0", "-t7z", "-p" + PASSWORD, o, "modloader"])
            make("hidden-names.7z", lambda o: [seven, "a", "-bso0", "-bsp0", "-t7z", "-mhe=on", "-p" + PASSWORD, o, "modloader"])
        for name, path in made.items():
            root = os.path.join(scratch, "mods-" + name)
            a = run(root, path)
            check(name + ": no password asks", a.get("error") == "mod_password" and not a.get("password_wrong"), a)
            if name == "zipcrypto.zip":
                check(name + ": the comment's password is offered", a.get("password_hint") == PASSWORD, a)
            a = run(root, path, "wrong")
            check(name + ": a wrong one asks again", a.get("error") == "mod_password" and a.get("password_wrong") is True, a)
            check(name + ": and nothing is installed", not os.path.isdir(os.path.join(root, "Test Mod")))
            a = run(root, path, PASSWORD)
            check(name + ": the right one installs", a.get("result") == "ok" and a.get("mods") == ["Test Mod"], a)
            check(name + ": and the files are all there", os.path.getsize(os.path.join(root, "Test Mod", "a.txd")) == 4000)
        if not made:
            print("[mods-password] SKIP everything: no zip and no 7-Zip on this computer")
    finally:
        shutil.rmtree(scratch, ignore_errors=True)
    if failures:
        sys.exit("mods_password_check: FAILED: " + "; ".join(failures))
    print("[mods-password] PASS")


if __name__ == "__main__":
    main()
