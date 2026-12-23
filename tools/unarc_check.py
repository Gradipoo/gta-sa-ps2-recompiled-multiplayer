#!/usr/bin/env python3
"""The built-in .7z / .rar reader (src/util/unarc.h) and the installer around it, on made-up files: no game, no real mod.

  * every method: .7z files made with 7-Zip when one is installed (7zz / 7z / 7za; else SKIP), .rar files made here
    (tests/unarc/make_rar.cpp), each unpacked and compared byte for byte
  * the same .rar files with another reader (unar) when --cross is given: it says whether our .rar writer is right
  * what cannot be unpacked (a password, one part of several, a method nobody here knows, too much memory, damage) gives its message
  * the phone's installer (launcher/model/mods_native.cpp built with SA_MODEXT_RUNS=0) with .7z / .rar: names that leave the folder,
    links, a size that lies, a damaged file in the middle: refused, and nothing is left half installed; a program inside is left out
  * --fuzz N: N broken archives through a build with the address and undefined-behaviour checks (clang or gcc, not on Windows)

    python3 tools/unarc_check.py [--fuzz 20000] [--seed 1] [--cross] [--keep FOLDER]

Exits non-zero on a failure.
"""
import argparse
import hashlib
import json
import os
import random
import shutil
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402  Checks
import headless  # noqa: E402

READER = "src/util/unarc.cpp"
HEADERS = ["src/util/unarc*.h", "src/util/crc32.h", "src/util/bytes.h"]
# tests/unarc/unarc_cli.cpp: 10 + the Code
DAMAGED, PASSWORD, PARTS, UNSUPPORTED, MEMORY = 11, 12, 13, 14, 15

SEVEN = {
    "lzma": ["-m0=lzma"], "lzma lc8": ["-m0=lzma:lc=8:lp=0:pb=0"], "lzma lp4 pb4": ["-m0=lzma:lc=0:lp=4:pb=4"],
    "lzma2": ["-m0=lzma2"], "lzma2 blocks": ["-m0=lzma2:c=1m", "-mmt=2"], "ppmd": ["-m0=ppmd"], "ppmd small": ["-m0=ppmd:mem=1m:o=32"],
    "ppmd o2": ["-m0=ppmd:o=2"], "deflate": ["-m0=deflate"], "deflate64": ["-m0=deflate64"], "bzip2": ["-m0=bzip2"], "copy": ["-m0=copy"],
    "not solid": ["-ms=off"], "bcj": ["-mf=BCJ"], "bcj2": ["-mf=BCJ2"], "arm64": ["-mf=ARM64"], "arm": ["-mf=ARM"], "armt": ["-mf=ARMT"],
    "ppc": ["-mf=PPC"], "sparc": ["-mf=SPARC"], "delta": ["-mf=Delta:4"], "delta bzip2": ["-mf=Delta:2", "-m0=bzip2"],
    "best": ["-mx9"], "fast": ["-mx1"], "plain header": ["-mhc=off"],
}
RAR = {
    "stored": "store=1", "lz": "", "solid": "solid=1", "small blocks": "block=700", "delta": "filter=delta", "delta 1": "filter=delta channels=1",
    "e8": "filter=e8", "e9": "filter=e9", "solid e8 blocks": "solid=1 filter=e8 block=3000",
}
RAR5, RAR4 = dict(RAR, arm="filter=arm"), dict(RAR, rgb="filter=rgb", audio="filter=audio", ppmd="ppmd=1", unicode="unicode=1", **{
    "e8 and delta": "filter=e8delta", "ppmd solid": "ppmd=1 solid=1", "ppmd small": "ppmd=1 memory=1 order=4 block=5000", "ppmd e9": "ppmd=1 filter=e9"})


def samples(folder):
    """Files that make a packer use everything: text, something like program code, waves, noise, a long repeat, an empty one"""
    r = random.Random(7)
    words = [bytes(r.choice(b"abcdefghijklmnoprstuvw") for _ in range(r.randint(2, 9))) for _ in range(400)]
    code = bytearray()
    for i in range(30000):
        code += bytes([r.choice(b"\x55\x8b\x89\x83\x0f\xc3"), r.randrange(8)])
        if i % 7 == 0:
            code += b"\xe8" + struct.pack("<i", 4000 * r.randrange(40) - len(code))
    arm = b"".join(struct.pack("<I", 0x94000000 | r.randrange(1 << 12) if i % 5 == 0 else 0xF9400000 | r.randrange(1 << 10)) for i in range(20000))
    files = {
        "Car/readme.txt": b" ".join(r.choice(words) for _ in range(40000)), "Car/code.bin": bytes(code), "Car/arm.bin": arm,
        "Car/wave.wav": b"".join(struct.pack("<hh", (i * 37) % 2000 - 1000, (i * i // 90) % 3000 - 1500) for i in range(30000)),
        "Car/noise.bin": r.randbytes(50000), "Car/zero.bin": bytes(300000), "Car/empty.txt": b"", "Car/\u011e\u00fc\u015f \u8eca.dff": b"dff" * 400,
    }
    for name, data in files.items():
        p = os.path.join(folder, *name.split("/"))
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "wb") as f:
            f.write(data)
    return files


def hashes(folder):
    out = {}
    for d, _, names in os.walk(folder):
        for n in names:
            p = os.path.join(d, n)
            with open(p, "rb") as f:
                out[os.path.relpath(p, folder).replace(os.sep, "/")] = hashlib.sha1(f.read()).hexdigest()
    return out


class Run:
    def __init__(self, work, check):
        self.work, self.check, self.made, self.skipped = work, check, 0, 0
        out = os.path.join(headless.ROOT, "build", "unarc_check")
        flags = ("-std=c++17", "-O2", "-Wall", "-Wextra")
        self.cli = headless.build_test("unarc_cli", ["tests/unarc/unarc_cli.cpp", READER], out_dir=out, deps=HEADERS, flags=flags, label="unarc")
        self.rar_writer = headless.build_test("make_rar", ["tests/unarc/make_rar.cpp"], out_dir=out, deps=HEADERS, flags=flags, label="unarc")
        self.seven = next((p for p in (shutil.which(n) for n in ("7zz", "7z", "7za")) if p), None)
        self.files = samples(os.path.join(work, "in"))
        self.want = hashes(os.path.join(work, "in"))

    def skip(self, what):
        self.skipped += 1
        print("  SKIP", what)

    def read(self, *args):
        r = subprocess.run([self.cli, *args], capture_output=True)
        return r.returncode, r.stderr.decode("utf-8", "replace").strip()

    def same(self, what, archive, folder, want):
        shutil.rmtree(folder, ignore_errors=True)
        os.makedirs(folder)
        code, text = self.read("extract", archive, folder)
        got = hashes(folder)
        self.check(code == 0 and got == want, "%s: unpacked, every file as it was%s" % (what, "" if code == 0 and got == want else " (%d %s %s)" % (
            code, text, sorted(k for k in set(got) | set(want) if got.get(k) != want.get(k))[:4])))

    def refused(self, what, code, word, *args):
        got, text = self.read("test", *args)
        self.check(got == code and word in text, "%s: %s" % (what, text if got == code and word in text else "expected %d %r, got %d %r" % (code, word, got, text)))

    def rar(self, name, options, names=None):
        """One archive of the sample files, or of `names` {name inside: bytes}"""
        path = os.path.join(self.work, name + ".rar")
        args = []
        for i, (n, data) in enumerate((names or self.files).items()):
            p = os.path.join(self.work, "in", *n.split("/"))
            if names:
                p = os.path.join(self.work, "member%d" % i)
                with open(p, "wb") as f:
                    f.write(data)
            args += [p, n]
        subprocess.run([self.rar_writer, path, *options.split(), "--", *args], check=True)
        self.made += 1
        return path

    def zip7(self, name, options, cwd, *items):
        path = os.path.join(self.work, name + ".7z")
        if os.path.exists(path):
            os.remove(path)
        r = subprocess.run([self.seven, "a", "-bso0", "-bsp0", "-bse0", "-mmt=2", *options, path, *items], cwd=cwd, stdin=subprocess.DEVNULL)
        self.made += r.returncode == 0
        return path if r.returncode == 0 else None


def methods(run, cross):
    out = os.path.join(run.work, "out")
    for name, options in SEVEN.items() if run.seven else []:
        path = run.zip7("m " + name, options, os.path.join(run.work, "in"), "Car")
        run.same("7z " + name, path, out, run.want) if path else run.skip("7z %s: this 7-Zip cannot make it" % name)
    if not run.seven:
        run.skip("the .7z files: no 7zz / 7z / 7za to make them with")
    unar = shutil.which("unar") if cross else None
    for version, table in ((5, RAR5), (4, RAR4)):
        for name, options in table.items():
            path = run.rar("r%d %s" % (version, name), "rar=%d %s" % (version, options))
            run.same("rar%d %s" % (version, name), path, out, run.want)
            if unar:  # for information: it has gaps of its own
                shutil.rmtree(out, ignore_errors=True)
                os.makedirs(out)
                subprocess.run([unar, "-q", "-D", "-o", out, path], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL, timeout=60)
                got = hashes(out)
                print("       unar agrees on %d of %d files" % (sum(got.get(k) == v for k, v in run.want.items()), len(run.want)))


def refused_files(run):
    small = {"Car/car.dff": b"RWDFF" * 2000, "Car/car.txd": b"TXD" * 3000}
    for v in (5, 4):
        run.refused("rar%d with a password" % v, PASSWORD, "password", run.rar("password", "rar=%d password=1" % v, small))
        run.refused("rar%d with a hidden list" % v, PASSWORD, "password", run.rar("hidden", "rar=%d headerpassword=1" % v, small))
        run.refused("rar%d part 1 of several" % v, PARTS, "split", run.rar("part", "rar=%d parts=1" % v, small))
        run.refused("rar%d, wrong checksum" % v, DAMAGED, "damaged", run.rar("crc", "rar=%d badcrc=1" % v, small))
    run.refused("rar4 with an unknown filter", UNSUPPORTED, "rare filter", run.rar("odd", "rar=4 oddfilter=1", {"Car/car.dff": b"RWDFF" * 30000}))
    run.refused("rar of version 2", UNSUPPORTED, "very old", run.rar("old", "rar=4 version=20", small))
    run.refused("rar of WinRAR 7", UNSUPPORTED, "WinRAR 7", run.rar("seven", "rar=5 version=1 dict=20", small))
    run.refused("rar5 with a 1 GB dictionary", MEMORY, "MB of memory", run.rar("big", "rar=5 dict=13 size=2000000000", small), "320")
    whole = open(run.rar("cut", "rar=5 block=900", small), "rb").read()
    cut, wrong = os.path.join(run.work, "short.rar"), 0
    for n in range(8, len(whole)):
        with open(cut, "wb") as f:
            f.write(whole[:n])
        wrong += run.read("test", cut)[0] != DAMAGED
    # (cut exactly between two files it is a shorter archive: RAR does not count its files)
    run.check(wrong <= 5, "a .rar cut off at each byte: damaged, but for %d places between two files" % wrong)
    with open(cut, "wb") as f:
        f.write(b"Rar!\x1a\x07\x01\x00" + bytes(100))
    run.refused("a .rar with nothing in it", DAMAGED, "damaged", cut)
    if not run.seven:
        return run.skip("broken .7z files: no 7-Zip to make them with")
    inside = os.path.join(run.work, "in")
    run.refused("7z with a password", PASSWORD, "password", run.zip7("p", ["-psecret"], inside, "Car"))
    run.refused("7z with a hidden list", PASSWORD, "password", run.zip7("ph", ["-psecret", "-mhe=on"], inside, "Car"))
    run.zip7("v", ["-v100k"], inside, "Car")
    run.refused("7z part 1 of several", PARTS, "split", os.path.join(run.work, "v.7z.001"))
    whole = open(run.zip7("c", ["-mx1"], inside, "Car"), "rb").read()
    cut = os.path.join(run.work, "short.7z")
    codes = set()
    for n in range(6, len(whole), len(whole) // 100):
        with open(cut, "wb") as f:
            f.write(whole[:n])
        codes.add(run.read("test", cut)[0])
    run.check(codes <= {DAMAGED, PARTS}, "a .7z cut off at 100 places: damaged or a part, %s" % sorted(codes))
    # a dictionary of 1.5 GB over a small file needs only the file's size; over a big one it is refused with the number
    run.same("7z with a 1.5 GB dictionary in its header", run.zip7("d", ["-mx1", "-m0=lzma2:d=1536m"], inside, "Car"), os.path.join(run.work, "out"), run.want)
    huge = os.path.join(run.work, "huge.bin")
    with open(huge, "wb") as f:
        f.truncate(600 << 20)
    path = run.zip7("huge", ["-mx1", "-m0=lzma:d=1024m:fb=5:mf=hc4:a=0"], run.work, "huge.bin") if run.big else None
    run.refused("7z that needs 600 MB", MEMORY, "600 MB of memory", path, "320") if path else run.skip("7z that needs 600 MB (--big makes it)")


def installer(run):
    """The phone's installer, through its command line"""
    import mods_parity_check
    exe = mods_parity_check.build(os.path.join(headless.ROOT, "build", "mods_native_check"), phone=True)
    n = [0]

    def install(what, path, word="", mods=()):
        n[0] += 1
        root = os.path.join(run.work, "i%d" % n[0], "mods")
        os.makedirs(root)
        r = subprocess.run([exe, root, "install", path], capture_output=True, encoding="utf-8", errors="replace")
        answer = json.loads(r.stdout.strip().splitlines()[-1]) if r.stdout.strip() else {}
        left = [f for f in os.listdir(root) if f not in mods and not f.startswith(("modmanager.ini", ".install", "mods.ini"))]
        outside = os.listdir(os.path.dirname(root)) != ["mods"]
        text = answer.get("message", "")
        good = answer.get("mods") == list(mods) if mods else "error" in answer and word in text
        run.check(good and not left and not outside, "phone, %s: %s%s" % (what, text, "" if good and not left and not outside else " | %s %s %s" % (answer, left, outside)))
        return root

    dff = b"RWDFF" * 400
    for v in (5, 4):
        s = "rar=%d " % v
        root = install("rar%d" % v, run.rar("Good Car", s + "solid=1", {"Good Car/car.dff": dff, "Good Car/car.txd": b"t" * 5000, "Good Car/readme.txt": b"hi"}), mods=["Good Car"])
        run.check(open(os.path.join(root, "Good Car", "car.dff"), "rb").read() == dff, "phone, rar%d: the file is right" % v)
        install("a name that leaves the folder", run.rar("slip", s, {"../evil.dff": dff, "Car/ok.dff": dff}), "unsafe path")
        install("a name with a drive", run.rar("drive", s, {"C:/evil.dff": dff}), "unsafe path")
        install("a full path", run.rar("full", s, {"/etc/evil.dff": dff}), "unsafe path")
        install("a link", run.rar("link", s + "link=1", {"Car/link.dff": b"/etc/passwd", "Car/ok.dff": dff}), "holds a link")
        root = install("a program under a mod's name is left out", run.rar("native", s, {"Car/a.txd": dff, "Car/ok.dff": b"\x7fELF" + dff}), mods=["Car"])
        run.check(sorted(f for f in os.listdir(os.path.join(root, "Car")) if f.endswith((".txd", ".dff"))) == ["a.txd"], "phone, rar%d: only the mod's file is there (%s)" % (v, os.listdir(os.path.join(root, "Car"))))
        install("a file that says 9 GB", run.rar("big", s + "size=%d" % (9 << 30), {"Car/car.dff": random.Random(3).randbytes(20 << 20)}), "damaged")
        install("a damaged file in the middle", run.rar("bad", s + "badcrc=1", {"Car/a.dff": dff, "Car/b.dff": dff}), "damaged")
        install("a password", run.rar("lock", s + "password=1", {"Car/a.dff": dff}), "Repack it as a .zip without a password on a computer")
        install("one part of several", run.rar("parts", s + "parts=1", {"Car/a.dff": dff}), "repack them as one .zip on a computer")
        install("no mod in it", run.rar("none", s, {"notes.txt": b"hi"}), "no mod files")
        install("the same name twice", run.rar("twice", s, {"Two/car.dff": dff, "Two/CAR.DFF": b"other"}), mods=["Two"])
    if not run.seven:
        return run.skip("the phone's .7z installs: no 7-Zip to make them with")
    src = os.path.join(run.work, "mod")
    os.makedirs(os.path.join(src, "Nice Car", "data"))
    for name in ("car.dff", "car.txd", "data/handling.cfg"):
        with open(os.path.join(src, "Nice Car", name), "wb") as f:
            f.write(dff)
    install("7z", run.zip7("Nice Car", [], src, "Nice Car"), mods=["Nice Car"])
    install("7z with a password", run.zip7("locked", ["-px", "-mhe=on"], src, "Nice Car"), "without a password")
    run.zip7("split", ["-v1k", "-m0=copy"], src, "Nice Car")
    for part in ("001", "002"):
        install("7z part %s of several" % part, os.path.join(run.work, "split.7z." + part), "repack them as one .zip on a computer")
    if run.big:
        many = os.path.join(run.work, "many", "Many")
        os.makedirs(many)
        for i in range(200001):
            open(os.path.join(many, "%d.dff" % i), "wb").close()
        install("7z with 200 001 files", run.zip7("many", ["-mx1"], os.path.dirname(many), "Many"), mods=["Many"])
    else:
        run.skip("7z with 200 001 files (--big makes it)")
    bomb = os.path.join(run.work, "bomb", "Bomb")
    os.makedirs(bomb)
    with open(os.path.join(bomb, "a.dff"), "wb") as f:
        f.truncate(200 << 20)
    install("7z of nothing but zeros", run.zip7("bomb", ["-mx1"], os.path.dirname(bomb), "Bomb"), mods=["Bomb"])


def fuzz(run, runs, seed):
    if os.name == "nt":
        return run.skip("--fuzz: needs the address checks of clang or gcc")
    exe = headless.build_test("unarc_fuzz", ["tests/unarc/unarc_fuzz.cpp", READER], out_dir=os.path.join(headless.ROOT, "build", "unarc_check"), deps=HEADERS, label="unarc",
                              flags=("-std=c++17", "-O1", "-g", "-DSA_UNARC_FUZZ", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"))
    small = {"a.dff": run.files["Car/readme.txt"][:6000], "b.bin": run.files["Car/code.bin"][:8000], "c.wav": run.files["Car/wave.wav"][:6000]}
    folder = os.path.join(run.work, "seed")
    os.makedirs(folder)
    for n, data in small.items():
        with open(os.path.join(folder, n), "wb") as f:
            f.write(data)
    seeds = [run.rar("s%d %s" % (v, n), "rar=%d %s" % (v, o), small) for v, t in ((5, RAR5), (4, RAR4)) for n, o in t.items()]
    if run.seven:
        seeds += [p for p in (run.zip7("s " + n, o, folder, ".") for n, o in SEVEN.items()) if p]
    r = subprocess.run([exe, str(runs), str(seed), os.path.join(run.work, "fuzz.tmp"), *seeds], capture_output=True, text=True, errors="replace")
    run.check(r.returncode == 0, "fuzz, %d seed archives, seed %d: %s" % (len(seeds), seed, r.stdout.strip()[-300:] if r.returncode == 0 else (r.stdout + r.stderr)[-3000:]))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--fuzz", type=int, default=0, metavar="N", help="N broken archives through a build with the address checks")
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--cross", action="store_true", help="read the made .rar files with unar too")
    ap.add_argument("--big", action="store_true", help="also make a .7z that needs 600 MB (about 2 GB of memory for 7-Zip) and one with 200 001 files")
    ap.add_argument("--keep", metavar="FOLDER", help="work there and keep it")
    a = ap.parse_args()
    check = gamectl.Checks()
    work = os.path.abspath(a.keep) if a.keep else tempfile.mkdtemp(prefix="sa_unarc_")
    os.makedirs(work, exist_ok=True)
    try:
        run = Run(work, check)
        run.big = a.big
        methods(run, a.cross)
        refused_files(run)
        installer(run)
        if a.fuzz:
            fuzz(run, a.fuzz, a.seed)
        print("unarc_check: %d archives made, %d skipped, %s" % (run.made, run.skipped, "%d FAILED" % len(check.fails) if check.fails else "all ok"))
    finally:
        if not a.keep:
            shutil.rmtree(work, ignore_errors=True)
    return 1 if check.fails else 0


if __name__ == "__main__":
    sys.exit(main())
