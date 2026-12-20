#!/usr/bin/env python3
"""Zips with files of gigabytes, on both installers (tools/mods.py and the launcher's native one): made-up packs only, no disc.

    python3 tools/mods_bigzip_check.py       (tools/mods_parity_check.py runs it too, so it is in the merge gates)

An .img over 1 GB comes out of a zip whole, with the bar moving inside it; a zip64 directory is read; a zip whose mods are over 2 GB
asks first; a part the player skipped is left out and named; a size that lies (either way), a zip bomb, a full disk (said beforehand
and found while writing), a Cancel in the middle of the big file and a killed install leave nothing but the mods that were there.
The big file is zeros with a little noise, so the zip is small; about 1.2 GB of disk is used for a moment, once per installer.
"""
import json
import os
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

GB = 1 << 30
BIG = 1100 << 20  # over the 1 GB that used to be the most
PACK = ["--pack-id", "big-pack", "--pack-name", "Big Pack", "--pack-version", "1"]
NOISE = os.urandom(24 << 10)
BLOCK = NOISE + bytes((1 << 20) - len(NOISE))  # packs to about 1/40: a real texture archive's is 1.5 to 4, the bomb rule starts at 500
failures = []


def check(ok, what, detail=""):
    print("[bigzip] %s %s" % ("ok  " if ok else "FAIL", what))
    if not ok:
        failures.append("bigzip: %s %s" % (what, str(detail)[:300]))


def game_zip(path, big_bytes, zip64=False, packed=True, part="Huge Textures 1.2", more=()):
    """A made-up PC game folder: its own files, a small car and a part with one .img of `big_bytes`."""
    limit = zipfile.ZIP64_LIMIT
    if zip64:
        zipfile.ZIP64_LIMIT = 1  # every size and offset goes to the zip64 fields, as in a zip over 4 GB
    try:
        with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED, compresslevel=1) as z:
            for name in ("gta_sa.exe", "audio/a.dat", "models/gta3.img", "data/gta.dat", "modloader/Small Car/car.dff",
                         "modloader/Small Car/car.txd", "CLEO/a.cs"):
                z.writestr("Game/" + name, b"x" * 300)
            for name in more:
                z.writestr("Game/modloader/%s/a.dff" % name, b"x" * 300)
            info = zipfile.ZipInfo("Game/modloader/%s/models/huge.img" % part)
            info.compress_type = zipfile.ZIP_DEFLATED if packed else zipfile.ZIP_STORED
            with z.open(info, "w", force_zip64=zip64) as f:
                for _ in range(big_bytes >> 20):
                    f.write(BLOCK)
    finally:
        zipfile.ZIP64_LIMIT = limit
    return path


def lying_zip(path, real_mb, says, packed=True):
    """A zip whose directory and local header say `says` bytes for an .img of `real_mb` MB."""
    game_zip(path, real_mb << 20, packed=packed)
    data = bytearray(open(path, "rb").read())
    for sig, at in ((b"PK\x01\x02", 24), (b"PK\x03\x04", 22)):
        i = data.find(b"huge.img")
        while i >= 0:
            h = data.rfind(sig, 0, i)
            if h >= 0 and i - h < 200:
                struct.pack_into("<I", data, h + at, says)
            i = data.find(b"huge.img", i + 1)
    open(path, "wb").write(data)
    return path


def fresh_mods(base):
    """An empty mods folder but for one earlier mod; returns it and its picture."""
    shutil.rmtree(base, ignore_errors=True)
    root = os.path.join(base, "mods")
    os.makedirs(os.path.join(root, "Old Car"))
    open(os.path.join(root, "Old Car", "old.dff"), "wb").write(b"old")
    return root, mods_picture(root)


def mods_picture(root):
    return sorted((os.path.relpath(os.path.join(d, n), root), os.path.getsize(os.path.join(d, n))) for d, dirs, files in os.walk(root)
                  for n in files), sorted(os.listdir(root))


def same_img(path, big_bytes):
    """Read piece by piece: every block is the one that was packed."""
    n = 0
    with open(path, "rb") as f:
        while True:
            b = f.read(1 << 20)
            if not b:
                return n == big_bytes
            if b != BLOCK:
                return False
            n += len(b)


class Python:
    name = "python"

    def env(self, root, extra):
        return dict(os.environ, SA_MODS_DIR=root, PYTHONUTF8="1", **(extra or {}))

    def argv(self, root, args):
        return [sys.executable, "-I", os.path.join(HERE, "mods.py"), "--progress", "json", *args]

    def call(self, root, args, extra=None):
        p = subprocess.run(self.argv(root, args), capture_output=True, text=True, env=self.env(root, extra))
        ev = [json.loads(line[4:]) for line in p.stdout.splitlines() if line.startswith("@sa ")]
        self.events = ev
        return next((e for e in reversed(ev) if "result" in e or "error" in e), {"error": "error", "message": p.stderr[-400:]})

    def cancel(self, root, args):
        """Cancel (SIGTERM) once 40 MB of the big file are written."""
        p = subprocess.Popen(self.argv(root, args), stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True,
                             env=self.env(root, {"SA_MODS_TEST_SLOW_MS": "5"}),
                             **({"creationflags": subprocess.CREATE_NEW_PROCESS_GROUP} if os.name == "nt" else {}))  # Windows: Ctrl+Break reaches a group
        seen = 0
        for line in p.stdout:
            if line.startswith("@sa ") and '"bytes_done"' in line:
                seen = json.loads(line[4:])["bytes_done"]
                if seen > 40 << 20:
                    p.send_signal(signal.CTRL_BREAK_EVENT if os.name == "nt" else signal.SIGTERM)
                    break
        p.communicate(timeout=60)
        return seen > 40 << 20 and p.returncode != 0


class Native:
    name = "native"

    def __init__(self, exe):
        self.exe = exe

    def call(self, root, args, extra=None):
        p = subprocess.run([self.exe, root, *args], capture_output=True, text=True, env=dict(os.environ, **(extra or {})))
        self.events = None
        return json.loads(p.stdout.strip().splitlines()[-1]) if p.stdout.strip() else {"error": "crash", "message": p.stderr[-400:]}

    def cancel(self, root, args):
        return self.call(root, args, {"SA_MODS_CLI_CANCEL_MB": "40"}).get("error") == "cancelled"


def small_disk(scratch):
    """A real disk of 24 MB, mounted (macOS only); None where it cannot be made."""
    if sys.platform != "darwin" or not shutil.which("hdiutil"):
        return None, None
    image, mount = os.path.join(scratch, "disk.dmg"), os.path.join(scratch, "disk")
    os.makedirs(mount)
    ok = subprocess.run(["hdiutil", "create", "-quiet", "-size", "24m", "-fs", "HFS+", "-volname", "sa-bigzip", image]).returncode == 0 and \
        subprocess.run(["hdiutil", "attach", "-quiet", "-nobrowse", "-mountpoint", mount, image]).returncode == 0
    return (mount, lambda: subprocess.run(["hdiutil", "detach", "-quiet", "-force", mount])) if ok else (None, None)


def run_side(side, scratch, zips):
    def step(what):
        return "%s: %s" % (side.name, what)

    def refused(what, args, code, words="", extra=None, root=None):
        base = root or os.path.join(scratch, side.name)
        mods_root, before = fresh_mods(base)
        out = side.call(mods_root, args, extra)
        check(out.get("error") == code and words in out.get("message", ""), step(what + " (%s)" % code), out)
        check(mods_picture(mods_root) == before, step("...and nothing is left of it"), mods_picture(mods_root))

    # an .img over 1 GB, whole, by a directory with zip64 fields
    root, before = fresh_mods(os.path.join(scratch, side.name))
    out = side.call(root, ["install", zips["big"], *PACK])
    made = sorted(out.get("mods", []))
    check(made == ["CLEO scripts", "Huge Textures 1.2", "Small Car"], step("a zip with an .img of %d MB installs (%s)" % (BIG >> 20, ", ".join(made))), out)
    img = os.path.join(root, "Huge Textures 1.2", "models", "huge.img")
    check(os.path.isfile(img) and same_img(img, BIG), step("...and the .img is complete, byte for byte"))
    if side.events:
        inside = {e["bytes_done"] for e in side.events if e.get("mod") == "Huge Textures 1.2"}
        check(len(inside) > 3, step("...and the bar moves inside the big file (%d steps)" % len(inside)))
    shutil.rmtree(root)

    root, before = fresh_mods(os.path.join(scratch, side.name))
    out = side.call(root, ["install", zips["big"], *PACK, "--skip", "huge textures"])
    check(sorted(out.get("mods", [])) == ["CLEO scripts", "Small Car"] and
          [(x["what"], x["bytes"], x["why"]) for x in out.get("left", []) if x["why"] == "not chosen"] == [("modloader/Huge Textures 1.2", BIG, "not chosen")],
          step("--skip leaves the big part out and says so"), out)

    root, before = fresh_mods(os.path.join(scratch, side.name))
    check(side.cancel(root, ["install", zips["big"], *PACK]), step("Cancel in the middle of the big file stops the install"))
    check(mods_picture(root) == before, step("...and nothing is left of it"), mods_picture(root))

    refused("over 2 GB asks first", ["install", zips["huge"], *PACK], "mod_ask_big", "Install it anyway?")
    refused("a full disk is said before anything is written", ["install", zips["big"], *PACK], "no_space", "1.1 GB", {"SA_MODS_FREE_BYTES": str(GB)})
    refused("an .img over 8 GB is too big", ["install", zips["over8"], "--one", "--big"], side.toobig, "larger than 8192 MB")
    refused("a file that says 5 MB and is 20", ["install", zips["says_less"], *PACK], "mod_bad_archive", "damaged")
    refused("a file that says 60 MB and is 20", ["install", zips["says_more"], *PACK], "mod_bad_archive")
    refused("a file that says 3.9 GB and is 20 MB (a bomb's ratio)", ["install", zips["bomb"], *PACK, "--big"], "mod_failed", "suspicious compression ratio")
    # what a killed install leaves: the staging folder; `cleanup` takes it away
    root, before = fresh_mods(os.path.join(scratch, side.name))
    os.makedirs(os.path.join(root, ".staging", "0-1", "x"))
    open(os.path.join(root, ".staging", "0-1", "x", "half.img"), "wb").write(b"half")
    out = side.call(root, ["cleanup"])
    check(out.get("result") == "ok" and mods_picture(root) == before, step("cleanup removes what a killed install left"), mods_picture(root))


def bigzip_cases(exe, phone_exe, scratch):
    """Every case on both installers; the failures as texts."""
    del failures[:]
    os.makedirs(scratch, exist_ok=True)
    zips = {"big": game_zip(os.path.join(scratch, "big.zip"), BIG, zip64=True)}
    for name, says in (("says_less", 5 << 20), ("says_more", 60 << 20), ("bomb", 0xF9000000)):
        zips[name] = lying_zip(os.path.join(scratch, name + ".zip"), 20, says)
    # more than 2 GB in all and, next, an .img over 8 GB: only the directory says so (both are refused before a byte is read)
    zips["huge"] = lying_zip(os.path.join(scratch, "huge.zip"), 20, (20 << 20) * 120, packed=False)
    zips["over8"] = over8(os.path.join(scratch, "over8.zip"))
    sides = [Python(), Native(exe)]
    sides[0].toobig, sides[1].toobig = "mod_too_big", "mod_failed"
    try:
        for side in sides:
            run_side(side, scratch, zips)
        mount, detach = small_disk(scratch)
        if mount:
            try:  # the check is told there is room, then the disk really fills up
                for side in sides:
                    root, before = fresh_mods(os.path.join(mount, side.name))
                    out = side.call(root, ["install", noise_zip(os.path.join(scratch, "noise.zip")), *PACK], {"SA_MODS_FREE_BYTES": str(50 * GB)})
                    check(out.get("error") == "no_space" and "filled up" in out.get("message", ""), "%s: a disk that fills up while a big file is written is said" % side.name, out)
                    check(mods_picture(root) == before, "%s: ...and nothing is left of it" % side.name, mods_picture(root))
            finally:
                detach()
        else:
            print("[bigzip] NOT RUN: a disk that really fills up (needs macOS hdiutil)")
        phone = Native(phone_exe)  # a phone has the same rules: the big part is installed too
        root, before = fresh_mods(os.path.join(scratch, "phone"))
        out = phone.call(root, ["install", zips["big"], *PACK])
        check(any("Huge" in m for m in out.get("mods", [])) and "Small Car" in out.get("mods", []), "phone: the part with the big file is installed, as on a computer", out)
    finally:
        shutil.rmtree(scratch, ignore_errors=True)
    return list(failures)


def noise_zip(path):
    """40 MB that do not pack: more than the small disk holds."""
    with zipfile.ZipFile(path, "w", zipfile.ZIP_STORED) as z:
        z.writestr("Noise/models/a.img", os.urandom(40 << 20))
    return path


def over8(path):
    """One .img that says 9 GB in its zip64 field."""
    game = zipfile.ZipFile(path, "w")
    with game as z:
        info = zipfile.ZipInfo("Too Big/models/a.img")
        z.writestr(info, b"x" * 1000)
        z.getinfo("Too Big/models/a.img").file_size = 9 * GB
        z.getinfo("Too Big/models/a.img").compress_size = 3 * GB
    return path


def main():
    import mods_parity_check
    out = os.path.join(mods_parity_check.ROOT, "build", "mods_native_check")
    scratch = tempfile.mkdtemp(prefix="mods_bigzip_")
    try:
        bad = bigzip_cases(mods_parity_check.build(out), mods_parity_check.build(out, phone=True), os.path.join(scratch, "work"))
    finally:
        shutil.rmtree(scratch, ignore_errors=True)
    print("[bigzip] %s" % ("all passed" if not bad else "%d FAILED" % len(bad)))
    for b in bad:
        print("  " + b)
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
