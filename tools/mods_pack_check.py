#!/usr/bin/env python3
"""Desktop check (no game, no disc, a scratch mods folder) of installing a mod pack with progress: tools/mods.py install with the
flags a recipe adds (tools/mod_packs.py), the events the launcher shows (stage, MB of MB, n of m mods, the part's name), a full disk,
a cancel in the middle, a broken zip, paths that escape, installing twice, updating to a newer version, parts left off, remove-pack.
Synthetic files only, made here.

    python3 tools/mods_pack_check.py
"""
import hashlib  # dup-ok: the import header every check script starts with, nothing to share
import json
import os
import signal
import subprocess
import sys
import tempfile
import time
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mod_packs  # noqa: E402

MODS = os.path.join(HERE, "mods.py")
failures = []


def check(ok, what):
    print(("ok   " if ok else "FAIL ") + what)
    if not ok:
        failures.append(what)


def pack_files(version="1", many=300, big_mb=40):
    """A made-up PC game folder: its own files, modloader/ with parts (one large, one with a few hundred small files), CLEO/."""
    f = {"gta_sa.exe": b"MZ", "audio/a.dat": b"a", "models/gta3.img": b"g" * 100, "data/gta.dat": b"x",
         "modloader/modloader.ini": b"[Profiles.Default.Priority]\nProper Vehicles Retex = 70\n",
         "modloader/Urbanize/fix.dff": b"f" + version.encode(), "modloader/Urbanize/fix.txd": b"t",
         "modloader/Proper Vehicles Retex/big.txd": os.urandom(1 << 20) * big_mb, "modloader/Proper Vehicles Retex/car.dff": b"c" + version.encode(),
         "modloader/Proper Player Retex/ped.dff": b"p", "modloader/Proper Player Retex/ped.txd": b"q",
         "modloader/Plugins Only/x.asi": b"MZ", "CLEO/Scripts/a.cs": b"s", "CLEO/Plug.cleo": b"MZ"}
    for i in range(many):
        f["modloader/Proper Player Retex/skins/s%03d.txd" % i] = b"s%d" % i
    return f


def pack_zip(path, files, extra=None):
    with zipfile.ZipFile(path, "w", zipfile.ZIP_STORED) as z:
        for rel, data in files.items():
            z.writestr(rel, data)
        for name, data in (extra or {}).items():
            z.writestr(name, data)


def folder_digest(root):
    h = hashlib.sha1()
    for d, dirs, files in sorted(os.walk(root)):
        dirs.sort()
        for n in sorted(files):
            p = os.path.join(d, n)
            h.update(os.path.relpath(p, root).encode())
            h.update(open(p, "rb").read())
    return h.hexdigest()


def run(root, args, env=None, wait=True):
    e = dict(os.environ, SA_MODS_DIR=root, SA_PROGRESS="json", **(env or {}))
    e.pop("SA_MODS_FREE_BYTES", None) if not (env and "SA_MODS_FREE_BYTES" in env) else None
    proc = subprocess.Popen([sys.executable, "-I", MODS, "--progress", "json"] + args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            text=True, env=e)
    if not wait:
        return proc
    out = proc.communicate()[0]
    return proc.returncode, events(out), out


def events(out):
    ev = []
    for line in out.splitlines():
        if line.startswith("@sa "):
            ev.append(json.loads(line[4:]))
    return ev


def part_ini(root, name):
    v = {}
    for line in open(os.path.join(root, name, "mod.ini"), encoding="utf-8"):
        k, s, x = line.partition("=")
        if s:
            v[k.strip()] = x.strip()
    return v


def listed_mods(root):
    code, ev, _ = run(root, ["list"])
    return [e for e in ev if e.get("result") == "ok"][-1]["mods"]


def stop_while_unpacking(root, zip_path, flags, stop):
    """An install of `zip_path` into `root` (made with one older mod) that `stop(proc)` ends once the unpack is under way; the tree
    hash from before it. Returns (before, seen the unpack, proc)."""
    os.makedirs(os.path.join(root, "Old Car"))
    open(os.path.join(root, "Old Car", "old.dff"), "wb").write(b"old")
    before = folder_digest(root)
    proc = run(root, ["install", zip_path] + flags, {"SA_MODS_TEST_SLOW_MS": "20"}, wait=False)
    seen = False
    for line in proc.stdout:
        if line.startswith("@sa ") and '"stage": "unpack"' in line:
            seen = True
        if seen and line.startswith("@sa ") and '"progress"' in line:
            time.sleep(0.3)
            stop(proc)
            break
    proc.communicate(timeout=60)
    return before, seen, proc


def main():
    recipe = next(r for _, r in mod_packs.load_all() if r["id"] == "tde-20th-anniversary")
    flags = mod_packs.install_args(recipe)
    with tempfile.TemporaryDirectory(prefix="sa-pack-check-") as tmp:
        home = os.path.join(tmp, "home")
        root = os.path.join(home, "mods")
        os.makedirs(root)
        # an earlier mod of the player: must never change
        os.makedirs(os.path.join(root, "Old Car"))
        open(os.path.join(root, "Old Car", "old.dff"), "wb").write(b"old")
        open(os.path.join(root, "modmanager.ini"), "w").write("[enabled]\nOld Car=1\n\n[priority]\n\n[allow]\n")
        before = folder_digest(root)
        zp = os.path.join(tmp, "TDE pack.zip")
        pack_zip(zp, pack_files("1"))

        # recognition by names inside (not a hash)
        names = mod_packs.names_of(zp)
        check(mod_packs.match(recipe, names, os.path.getsize(zp), zp)[0] == "sure", "the made-up pack is recognised by its folder names")
        other = os.path.join(tmp, "other.zip")
        pack_zip(other, {"modloader/Cars/a.dff": b"d", "models/x.txd": b"t", "data/a.dat": b"d", "modloader/Bikes/b.dff": b"d"})
        check(mod_packs.match(recipe, mod_packs.names_of(other), None, other)[0] == "no", "another game folder zip is not that pack")

        # full disk: nothing written, the reason in plain words, earlier mods untouched
        code, ev, out = run(root, ["install", zp] + flags, {"SA_MODS_FREE_BYTES": str(10 << 20)})
        check(code != 0 and any(e.get("error") == "no_space" for e in ev), "a full disk stops the install with no_space")
        check(any("Free some space" in e.get("message", "") for e in ev), "...and says what to do")
        check(folder_digest(root) == before and not os.path.exists(os.path.join(root, ".staging")), "...and the earlier mods and the folder are untouched")

        # broken zip, escaping paths
        broken = os.path.join(tmp, "broken.zip")
        data = open(zp, "rb").read()
        open(broken, "wb").write(data[: len(data) // 2])
        code, ev, _ = run(root, ["install", broken] + flags)
        check(code != 0 and any(e.get("error") == "mod_bad_archive" for e in ev) and folder_digest(root) == before, "a cut-off zip is refused, nothing changes")
        for evil in ("../escape.dff", "modloader/../../x.txd", "/abs/x.dff", "C:/x.dff"):
            esc = os.path.join(tmp, "evil.zip")
            pack_zip(esc, pack_files(many=2, big_mb=1), {evil: b"x"})
            code, ev, _ = run(root, ["install", esc] + flags)
            check(code != 0 and any(e.get("error") == "mod_unsafe" for e in ev) and folder_digest(root) == before
                  and not os.path.exists(os.path.join(tmp, "escape.dff")), "path %s is refused, nothing written" % evil)

        # a normal install: stages in order, real numbers, n of m mods, names
        code, ev, out = run(root, ["install", zp] + flags)
        check(code == 0, "the pack installs (exit %s)" % code)
        stages = [e["stage"] for e in ev if "stage" in e]
        check(stages == ["check", "space", "unpack", "sort", "finish"], "stages in order: %s" % stages)
        prog = [e for e in ev if "progress" in e and e.get("bytes_total")]
        check(prog and prog[-1]["bytes_done"] == prog[-1]["bytes_total"] and prog[-1]["total"] >= 40, "the megabytes add up to the whole (%s of %s MB)" %
              (prog[-1]["progress"], prog[-1]["total"]) if prog else "progress events")
        check(all(a["bytes_done"] <= b["bytes_done"] for a, b in zip(prog, prog[1:]) if a["bytes_total"] == b["bytes_total"]), "the bytes only go up")
        check(any(e.get("mod") == "Proper Vehicles Retex" for e in prog), "the current part's name is in the events")
        check(any(e.get("mods_total", 0) >= 3 for e in prog) and prog[-1]["mods_done"] == prog[-1]["mods_total"], "n of m mods is counted")
        result = [e for e in ev if e.get("result") == "ok"][-1]
        mods = listed_mods(root)
        names_now = sorted(m["name"] for m in mods)
        check(names_now == ["CLEO scripts", "Old Car", "Proper Player Retex", "Proper Vehicles Retex", "Urbanize"], "mods made: %s" % names_now)
        by = {m["name"]: m for m in mods}
        check(all(by[n]["pack"] == recipe["name"] and by[n]["pack_id"] == recipe["id"] and by[n]["pack_version"] == recipe["version"]
                  for n in names_now if n != "Old Car"), "every part carries pack= pack_id= pack_version=")
        check(by["Urbanize"]["pack"] == recipe["name"] and by["Urbanize"]["pack_id"] == recipe["id"], "parts carry pack= and pack_id=")
        check(by["Urbanize"]["pack_version"] == recipe["version"], "parts carry the recipe's pack_version")
        check(by["Urbanize"]["enabled"] is False and by["Proper Vehicles Retex"]["enabled"] is True, "the part the recipe leaves off is installed switched off")
        check(by["Proper Vehicles Retex"]["priority"] == 70, "the pack's modloader.ini priority is kept")
        check(result["left_off"] == ["Urbanize"], "the result names the part left off")
        check(any("asi" in x["what"].lower() or "plug-ins" in x["what"].lower() for x in result["left"]), "the result lists what was left out (plug-ins)")
        check(os.path.exists(os.path.join(root, "Proper Player Retex", "skins", "s299.txd")), "the few hundred small files arrived")
        check(not os.path.exists(os.path.join(root, "Proper Player Retex", "..", "gta_sa.exe")) and not os.path.exists(os.path.join(root, "gta_sa.exe")), "no game file copied")
        check(not os.path.exists(os.path.join(root, ".install-journal.json")) and not os.path.exists(os.path.join(root, ".staging")), "no journal or staging left")
        check(open(os.path.join(root, "Old Car", "old.dff"), "rb").read() == b"old" and by["Old Car"]["enabled"], "the earlier mod is unchanged")

        # the player switches a part on, then installs twice: same names, the player's switch stays, no copies
        code, ev, _ = run(root, ["enable", "Urbanize"])
        code, ev, _ = run(root, ["install", zp] + flags)
        names_twice = sorted(m["name"] for m in listed_mods(root))
        check(code == 0 and names_twice == names_now, "installing twice makes no copies (%s)" % names_twice)
        by = {m["name"]: m for m in listed_mods(root)}
        check(by["Urbanize"]["enabled"] is True, "installing again keeps what the player switched on")
        bin_dir = os.path.join(home, "mods-removed")
        check(os.path.isdir(bin_dir) and len(os.listdir(bin_dir)) == 4, "the older copies went to mods-removed, not deleted (%d)" % len(os.listdir(bin_dir)) if os.path.isdir(bin_dir) else "mods-removed")

        # an update to a newer version: parts replaced, new version recorded
        zp2 = os.path.join(tmp, "TDE pack v2.zip")
        pack_zip(zp2, pack_files("2"))
        newer = dict(recipe, version="2.1.0")
        code, ev, _ = run(root, ["install", zp2] + mod_packs.install_args(newer))
        result = [e for e in ev if e.get("result") == "ok"][-1]
        check(code == 0 and sorted(result["replaced"]) == sorted(n for n in names_now if n != "Old Car"), "an update replaces the old parts (%s)" % result.get("replaced"))
        check(open(os.path.join(root, "Urbanize", "fix.dff"), "rb").read() == b"f2" and part_ini(root, "Urbanize")["pack_version"] == "2.1.0", "the new files and version are there")

        # cancel in the middle: SIGTERM while unpacking; nothing of the pack, earlier mods the same
        root2 = os.path.join(tmp, "home2", "mods")
        before2, seen, proc = stop_while_unpacking(root2, zp, flags, lambda p: p.send_signal(signal.SIGTERM))
        check(seen and proc.returncode != 0, "cancel: the install stopped (exit %s)" % proc.returncode)
        check(folder_digest(root2) == before2 and not os.path.exists(os.path.join(root2, ".staging")), "cancel: no half-installed mods, no staging, earlier mods the same")
        code, ev, _ = run(root2, ["install", zp] + flags)
        check(code == 0 and "Urbanize" in [m["name"] for m in listed_mods(root2)], "after a cancel the same install runs again from the start")

        # a stop in the middle of moving (a kill): the journal puts it back, the next command cleans up
        root3 = os.path.join(tmp, "home3", "mods")
        os.makedirs(os.path.join(root3, "Old Car"))
        open(os.path.join(root3, "Old Car", "old.dff"), "wb").write(b"old")
        before3 = folder_digest(root3)
        os.makedirs(os.path.join(root3, ".staging", "x"))
        os.makedirs(os.path.join(root3, "Urbanize"))
        open(os.path.join(root3, "Urbanize", "f.dff"), "wb").write(b"half")
        json.dump({"made": ["Urbanize"], "old": []}, open(os.path.join(root3, ".install-journal.json"), "w"))
        code, ev, _ = run(root3, ["cleanup"])
        check(code == 0 and folder_digest(root3) == before3 and not os.path.exists(os.path.join(root3, ".install-journal.json")), "cleanup undoes a half-moved install from its journal")

        # an older part of the pack was set aside (renamed) when the stop came: cleanup brings it back under its own name
        root4 = os.path.join(tmp, "home4", "mods")
        os.makedirs(os.path.join(root4, ".replaced-Urbanize"))
        open(os.path.join(root4, ".replaced-Urbanize", "fix.dff"), "wb").write(b"older")
        os.makedirs(os.path.join(root4, "Proper Vehicles Retex"))
        open(os.path.join(root4, "Proper Vehicles Retex", "half.dff"), "wb").write(b"half")
        json.dump({"made": ["Proper Vehicles Retex"], "old": [["Urbanize", ".replaced-Urbanize"]]}, open(os.path.join(root4, ".install-journal.json"), "w"))
        code, ev, _ = run(root4, ["cleanup"])
        check(code == 0 and open(os.path.join(root4, "Urbanize", "fix.dff"), "rb").read() == b"older" and not os.path.exists(os.path.join(root4, "Proper Vehicles Retex"))
              and not os.path.exists(os.path.join(root4, ".replaced-Urbanize")), "cleanup puts an older part back and removes the half-moved one")

        # Windows has no SIGTERM: Cancel ends the process outright (Popen.kill = TerminateProcess there, SIGKILL here), so nothing of the
        # tool runs; the launcher then runs `cleanup` (and at its next start, when a journal or staging folder is there)
        root5 = os.path.join(tmp, "home5", "mods")
        before5, seen, proc = stop_while_unpacking(root5, zp, flags, lambda p: p.kill())
        check(seen and os.path.isdir(os.path.join(root5, ".staging")), "a killed install leaves its staging folder (the tool had no chance to clean up)")
        code, ev, _ = run(root5, ["cleanup"])
        check(code == 0 and folder_digest(root5) == before5 and not os.path.exists(os.path.join(root5, ".staging")), "cleanup after a kill: the folder is as it was")

        # remove the whole pack with one command
        code, ev, _ = run(root, ["remove-pack", recipe["id"]])
        check(code == 0 and [m["name"] for m in listed_mods(root)] == ["Old Car"], "remove-pack moves every part away and leaves the other mods")
        # a single big mod gets the stages too
        single = os.path.join(tmp, "Big Car.zip")
        pack_zip(single, {"Big Car/car.dff": b"c", "Big Car/big.txd": os.urandom(1 << 20) * 8})
        code, ev, _ = run(root, ["install", single])
        check(code == 0 and [e["stage"] for e in ev if "stage" in e] == ["check", "space", "unpack", "sort", "finish"], "a single big mod shows the same stages")
        check(any(e.get("bytes_total", 0) >= 8 << 20 for e in ev), "...with real megabytes")
    print("all passed" if not failures else "%d FAILED" % len(failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
