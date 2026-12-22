#!/usr/bin/env python3
"""The on-phone pack build's runner (tools/device_pack.py) without a compiler or a disc: how the generated code is cut
into units, that a stopped build goes on where it was, the pause file, a failing compile, and the .sapack it writes.

Usage:  python3 tools/device_pack_check.py
"""
import json
import glob
import os
import shlex
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import device_pack as dp  # noqa: E402
import pack_content as pc  # noqa: E402

failures = []


def check(ok, what):
    print(("ok   " if ok else "FAIL ") + what)
    if not ok:
        failures.append(what)


# stands for the compiler: writes the -o file and the -MF list (the source and what it includes) and notes the unit it compiled; a
# source with "boom" in it fails
FAKE = r"""import sys
a = sys.argv[2:]
src, out = a[a.index("-c") + 1], a[a.index("-o") + 1]
if "boom" in open(src).read():
    sys.exit("boom")
text = open(src).read()
read = [src] + [x.split('"')[1] for x in text.splitlines() if x.startswith("#include")]
open(a[a.index("-MF") + 1], "w").write(out + ": " + " \\\n ".join(read) + "\n")
open(out, "w").write("obj " + "".join(open(x).read() for x in read))
import os
open("%s.%d" % (sys.argv[1], os.getpid()), "a").write(src + "\n")  # a file for each compile: two appends at once lose lines on Windows
"""


def put(path, text="x"):
    dp.write_if_changed(path, text)


# a compile command of the runtime's loader and of the pack's own entry file, as the CMake trees write them: the same code
# generation flags; the speed flags and the per-target defines differ
CMD_COMMON = ('--target=aarch64-none-linux-android29 -DPS2_RUNTIME_LOGS=1 -DSA_HAVE_VULKAN=1 -DSSE2NEON_PRECISE_DIV=1 -DANDROID '
              '-DSA_ID_EXTRA=5900u -DSA_PACK_ABI=\\"abi\\" -march=armv8-a+fp+simd+crypto+crc -O3 -std=gnu++20 -fPIC -march=armv8-a '
              '-ffp-contract=off -fno-strict-aliasing %s -DNDEBUG -fno-math-errno -fno-stack-protector %s -c f.cpp')


def source_tree(dest, crlf=False, junk=False):
    """The files the content id reads, copied from this checkout to `dest` (what a kit, a clone or an unpacked source holds)."""
    for rel in pc.content_files(dp.ROOT):
        src, to = os.path.join(dp.ROOT, rel), os.path.join(dest, rel)
        os.makedirs(os.path.dirname(to), exist_ok=True)
        data = open(src, "rb").read()
        open(to, "wb").write(data.replace(b"\n", b"\r\n") if crlf else data)
    if junk:
        for rel in ("third_party/PS2Recomp/ps2xRecomp/.DS_Store", "third_party/PS2Recomp/ps2xRecomp/build/x.cpp",
                    "game/sa/__pycache__/x.pyc", "game/sa/notes.md", "tools/other_script.py"):
            os.makedirs(os.path.dirname(os.path.join(dest, rel)), exist_ok=True)
            open(os.path.join(dest, rel), "w").write("junk")


def edit(root, rel, old, new):
    path = os.path.join(root, rel)
    text = open(path, encoding="utf-8").read()
    assert old in text, (rel, old)
    open(path, "w", encoding="utf-8").write(text.replace(old, new, 1))


def content_checks(work):
    """The content id (tools/pack_content.py): what it is the same for and what changes it. The computer's tree, a checkout
    elsewhere, a phone's copy of the kit, line endings, junk next to the sources: one id; a changed recompiler, config, glue,
    flag or interface id: another."""
    flags = dp.codegen_flags(CMD_COMMON % ("-O2", "-flto=thin"))
    pack_flags = dp.codegen_flags((CMD_COMMON % ("-O2", "-flto=thin")).replace("-DSA_PACK_ABI", "-Dps2GameLibrary_EXPORTS -DSA_PACK_ABI"))
    base = pc.content_id(dp.ROOT, "abi", flags)
    check(len(base) == 16 and all(c in "0123456789abcdef" for c in base), "the content id is 16 hex digits (%s)" % base)
    one, two = os.path.join(work, "checkout one", "gta"), os.path.join(work, "elsewhere", "deeper", "sa-recomp-copy")
    source_tree(one)
    source_tree(two, crlf=True, junk=True)
    check(pc.content_id(one, "abi", flags) == base, "the same id for a copy of the sources in another folder (paths do not count)")
    check(pc.content_id(two, "abi", flags) == base, "...with CRLF line endings, a .DS_Store, a build folder, a __pycache__ and unrelated files next to them")
    check(pc.content_id(one, "abi", pack_flags) == base, "the computer's pack flags (its own -D...EXPORTS) and the app's give the same id")
    for other, why in ((dp.codegen_flags(CMD_COMMON % ("-O1", "")), "another -O level and no LTO"),
                       (dp.codegen_flags((CMD_COMMON % ("-O2", "-flto=thin")) + " -g -fstack-protector-strong"), "hardening and debug flags")):
        check(pc.content_id(one, "abi", other) == base, "flags that only change speed do not change the id: %s" % why)
    for other, why in ((flags + ["-march=armv8.2-a"], "the processor baseline (armv8.0 -> armv8.2)"),
                       (flags + ["-ffast-math"], "a floating point option"), (flags + ["-DSA_HAVE_NEWTHING=1"], "a define of the runtime's headers")):
        check(pc.content_id(one, "abi", other) != base, "a flag that changes results changes the id: %s" % why)
    check(pc.content_id(one, "abi2", flags) != base, "another interface id: another id")
    saved = pc.MIN_REVISION
    try:
        pc.MIN_REVISION = saved + 1
        check(pc.content_id(one, "abi", flags) != base, "a raised MIN_REVISION: another id")
    finally:
        pc.MIN_REVISION = saved
    with open(os.path.join(dp.ROOT, "launcher", "model", "fixes.h"), encoding="utf-8") as f:
        texts = f.read()
    check(all("case %d:" % n in texts for n in range(1, pc.REVISION + 1)), "every fix up to REVISION %d has its sentence in launcher/model/fixes.h" % pc.REVISION)
    with open(os.path.join(dp.ROOT, "tools", "relocate_tables.py"), encoding="utf-8") as f:
        casino = "LOADEDVEH_CODE_PCS" in f.read()
    check(not casino or pc.REVISION >= 1, "the casino doors' change is in tools/relocate_tables.py: tools/pack_content.py REVISION has to be 1 (or more)")
    check(0 <= pc.PACK_REVISION <= pc.REVISION, "PACK_REVISION (%d: what a phone's pack is asked for) is none of the fixes or one of them" % pc.PACK_REVISION)
    check(pc.made_with() >= max(pc.REVISION, pc.MIN_REVISION), "what is made now carries the newest number")
    converter = pc.converter_id(dp.ROOT)
    check(pc.converter_id(one) == converter == pc.converter_id(two), "the converter's id: the same for a copy elsewhere, with CRLF and junk")
    # what is in it
    for rel, old, new, why in (
            ("third_party/PS2Recomp/ps2xRecomp/src/lib/code_generator.cpp", "\n", "\nint x = 1;\n", "the recompiler's source"),
            ("game/sa/sa.toml", "\n", "\nfoo = 1\n", "the config"),
            ("game/sa/functions.csv", "\n", "\nextra,0x1\n", "the function map"),
            ("src/android/pack_entry.cpp", "sa_pack_info", "sa_pack_info2", "the pack's own glue"),
            ("tools/relocate_tables.py", "\n", "\nX_CHANGED = 1\n", "a translation script"),
            ("tools/recompile.py", "def recompile(", "def recompile2(", "recompile.py's own code")):
        tree = os.path.join(work, "edit_" + os.path.basename(rel))
        source_tree(tree)
        edit(tree, rel, old, new)
        check(pc.content_id(tree, "abi", flags) != base, "changing %s changes the id" % why)
        check((pc.converter_id(tree) != converter) == (rel not in pc.GLUE), "...and the disc is converted again: %s" % ("no" if rel in pc.GLUE else "yes"))
    # what is not in it
    for rel, old, new, why in (
            ("tools/recompile.py", 'return "no generated code yet"', 'return "nothing generated"', "recompile.py's out-of-date logic (why_recompile)"),
            ("tools/recompile.py", "    return list(STAMP_INPUTS)", "    return list(STAMP_INPUTS)  # same", "an inline comment in recompile.py's helpers"),
            ("tools/relocate_tables.py", "\n", "\n# only a comment line\n", "a comment line in a script"),
            ("tools/recompile.py", "def step(title", "def step(heading", "a function of recompile.py that only says what happens"),
            ("third_party/PS2Recomp/ps2xRecomp/CMakeLists.txt", "\n", "\n# only a comment\n", "a comment in the recompiler's CMakeLists.txt"),
            ("src/android/pack_entry.cpp", "\n", "\n// only a comment line\n", "a comment line in the glue")):
        tree = os.path.join(work, "same_" + os.path.basename(rel) + str(len(why)))
        source_tree(tree)
        edit(tree, rel, old, new)
        check(pc.content_id(tree, "abi", flags) == base and pc.converter_id(tree) == converter, "not changing the id, no new conversion: %s" % why)
    # the staleness helper really drops only those functions
    body = "def a():\n    return 1\n\ndef why_recompile(x):\n    '''doc'''\n\n    return x\n\n\ndef b():\n    return 2\n"
    check(pc._without_defs(body, pc.STALENESS) == "def a():\n    return 1\n\ndef b():\n    return 2\n", "the staleness functions are cut out, the others stay")

    # the kit the phone carries: its copy of the sources gives the id the computer and the app give
    runtime = os.path.join(work, "runtime-tree")
    os.makedirs(runtime)
    json.dump([{"file": "/x/src/android/pack_loader.cpp", "command": "/c++ -I/x/sse2neon-1 " + CMD_COMMON % ("-O2", "-flto=thin")}],
              open(os.path.join(runtime, "compile_commands.json"), "w"))
    open(os.path.join(runtime, "sa_pack_abi.txt"), "w").write("abi\n")
    sse = os.path.join(work, "sse2neon-1")
    os.makedirs(sse)
    open(os.path.join(sse, "sse2neon.h"), "w").write("//")
    kit = os.path.join(work, "kit out")
    info = dp.make_kit(kit, runtime, sse)
    kit_json = json.load(open(os.path.join(kit, "kit.json")))
    check(os.path.isfile(os.path.join(kit, "tools", "pack_content.py")), "the kit carries tools/pack_content.py")
    check(info["content"] == kit_json["content"] == base, "the kit says the content id the computer's tree has (%s)" % kit_json["content"])
    # the phone computes it again from its copy, in another folder and Python process, without the repository
    probe = ("import sys, json; sys.path.insert(0, sys.argv[1] + '/tools'); import pack_content as pc; "
             "kit = json.load(open(sys.argv[1] + '/kit.json')); print(pc.content_id(sys.argv[1], kit['abi'], kit['flags']))")
    phone_kit = os.path.join(work, "data", "user", "0", "app.files", "phonebuild", "kit")
    shutil.copytree(kit, phone_kit)
    out = subprocess.run([sys.executable, "-I", "-c", probe, phone_kit], capture_output=True, text=True, cwd=work)
    check(out.stdout.strip() == base, "the phone's copy of the kit, elsewhere, gives the same id (%s %s)" % (out.stdout.strip(), out.stderr.strip()[-200:]))
    check(kit_json["content_rev"] == pc.made_with(), "the kit says the content revision")
    # the layout id: the tables' numbers of a generated tree, and the app's own -D numbers, in one form
    reloc = os.path.join(work, "relocate_tables.json")
    json.dump({"tables": {"cargen": {"old_base": 1, "new_base": 167247872, "capacity": 1000}, "cargrp": {"new_base": 167673856, "capacity": 64, "members": 64},
                          "carmods": {"new_base": 150994944, "capacity": 64}}, "id_extra": 5900}, open(reloc, "w"))
    layout = pc.layout_from_json(reloc)
    check(layout == "SA_CARGEN_BASE=167247872,SA_CARGEN_CAPACITY=1000,SA_CARGRP_BASE=167673856,SA_CARGRP_CAPACITY=64,SA_CARGRP_MEMBERS=64,"
                    "SA_CARMODS_SLOTS=64,SA_ID_EXTRA=5900", "the layout of a relocation file: %s" % layout)
    cmd = shlex.split("-DSA_CARGEN_BASE=0x9F80000u -DSA_CARGEN_CAPACITY=1000u -DSA_CARGRP_BASE=167673856u -DSA_CARGRP_CAPACITY=64u "
                      "-DSA_CARGRP_MEMBERS=64u -DSA_CARMODS_SLOTS=64u -DSA_ID_EXTRA=5900u -DSA_OTHER=1u -DSA_GAME=sa")
    check(pc.layout_from_flags(cmd) == layout, "the app's compile definitions give the same layout")
    check(pc.layout_from_json(os.path.join(work, "none.json")) == "", "no relocation file: no layout (nothing is checked)")


def kept_checks(work, gen, w, units, base, pch, compiled):
    """What counts as still right is the content of what went into an object, never a date; and the file a build leaves for the next."""
    build = lambda units=units, pch=pch, kept=None, compiler="", include=(): dp.compile_all(
        units, base, pch, w, 4, 4000, dp.Objects(w, compiler, include, kept))
    for d, _, names in os.walk(gen):
        for name in names:
            os.utime(os.path.join(d, name), (1577836800 + len(name), 1577836800))
    build()
    check(compiled() == 0, "other dates, the same content: nothing is compiled")
    build(compiler="another clang")
    check(compiled() == len(units), "another compiler: everything")
    build(compiler="another clang", pch=(pch[0], "another header"))
    check(compiled() == sum("pch" in u.flags for u in units), "a changed precompiled header: the units that use it")
    build()
    check(compiled() == len(units), "...and back: an object is never taken for what another compiler or header made")
    header = os.path.join(gen, "inc", "h.h")
    put(header, "one")
    target = os.path.join(gen, "overlays", "ovl_mc.cpp")
    put(target, '#include "%s"\n' % header)
    include = (os.path.join(gen, "first"), os.path.join(gen, "inc"))
    build(include=include)
    n, _ = compiled(), put(header, "two")
    build(include=include)
    check(compiled() == 1, "a header changed: the one unit that read it (%d before)" % n)
    put(os.path.join(gen, "first", "h.h"), "before it")
    build(include=include)
    check(compiled() == 1, "a new header of the same name in an earlier folder: compiled again")
    build(include=include)
    check(compiled() == 0, "...once")
    put(target)
    build()
    compiled()

    # broken states a stopped program can leave
    obj = os.path.join(w, "obj")
    open(os.path.join(obj, "u0000.o"), "w").write("half")
    open(os.path.join(obj, "u0001.json"), "w").write('{"command": ')
    os.remove(os.path.join(obj, "u0002.json"))
    build()
    check(compiled() == 3, "half an object, half a description, none: those three again")

    # the kept file
    shutil.rmtree(os.path.join(w, "generated"), ignore_errors=True)
    shutil.copytree(gen, os.path.join(w, "generated"))
    kept = os.path.join(work, "kept", "build.zip")
    size = dp.keep(kept, w, units, 0)
    check(size > 0 and os.listdir(os.path.dirname(kept)) == ["build.zip"], "a finished build leaves one file (%d bytes)" % size)

    def again(what, want, **how):
        shutil.rmtree(obj, ignore_errors=True)
        build(kept=kept, **how)
        n = compiled()
        check(n == want, "cleared work folder, kept file: %s (%d compiled)" % (what, n))

    again("nothing changed, nothing compiled", 0)
    put(os.path.join(gen, "ee", "fn_0040.cpp"), "changed")
    again("one changed file, its unit", 1)
    put(os.path.join(gen, "ee", "fn_0040.cpp"))
    again("another compiler, everything", len(units), compiler="another clang")
    good = open(kept, "rb").read()
    for what, data in (("cut off", good[:len(good) // 2]), ("empty", b""), ("a byte changed", good[:200] + bytes([good[200] ^ 255]) + good[201:])):
        open(kept, "wb").write(data)
        shutil.rmtree(obj, ignore_errors=True)
        build(kept=kept)
        n = compiled()
        check(n == len(units) if what != "a byte changed" else n <= len(units), "a kept file that is %s: compiled instead (%d)" % (what, n))
        check(all(open(os.path.join(obj, u.name + ".o")).read().startswith("obj ") for u in units), "...and every object is whole")
    check(dp.keep(kept, w, units, 1 << 62) == 0 and not os.listdir(os.path.dirname(kept)), "too little space: nothing is kept, not the old file either")

    # the converted code out of it: only what this version's converter made
    import recompile
    converted = os.path.join(w, "generated")
    recompile.write_stamp("sa", converted)
    dp.keep(kept, w, units, 0)
    before = recompile.generated_files(converted)
    shutil.rmtree(converted)
    dp.restore_generated(kept, converted, recompile.inputs_hash(), recompile.pack_content.made_with())
    check(recompile.generated_files(converted) == before and os.path.isfile(os.path.join(converted, "recompile_stamp.json")), "the converted code comes back whole")
    shutil.rmtree(converted)
    real = recompile.inputs_hash
    try:
        recompile.inputs_hash = lambda game="sa": "another converter"
        dp.restore_generated(kept, converted, recompile.inputs_hash(), 0)
        check(not os.path.exists(converted), "a changed converter: the kept converted code is left alone, the disc is converted")
    finally:
        recompile.inputs_hash = real
    check(dp.depfile_paths("a.o: /x/b\\ c.cpp \\\n  /y/d.h\n") == ["/x/b c.cpp", "/y/d.h"], "a compiler's list of files is read")


def game_checks():
    """What differs per game comes from its description, for every one whose app makes packs."""
    for path in sorted(glob.glob(os.path.join(dp.HERE, "games", "*.json"))):
        with open(path, encoding="utf-8") as f:
            description = json.load(f)
        if "phone_build" not in description.get("phone", {}).get("features", ()):
            continue
        name, tools, game = description["id"], description["tools"], dp.kit_game(description)
        modules = dp.kit_modules(description)
        own = {tools + "/" + s + ".py" for s in ("recompile", "toolchain", description["disc_module"])}
        check(own <= set(modules), "%s: the kit has its own recompile, toolchain and disc check" % name)
        check("tools/recompile.py" in modules and "tools/device_pack.py" in modules, "%s: ...and the shared ones they load" % name)
        check(os.path.isfile(os.path.join(dp.ROOT, *game["entry"].split("/"))), "%s: the pack's entry file is there" % name)
        check(bool(game["titles"]) == bool(game["title_variable"]), "%s: with several titles, how its tools are told which" % name)


def main():
    work = tempfile.mkdtemp(prefix="sa_device_pack_")
    try:
        gen, w = os.path.join(work, "gen"), os.path.join(work, "w")
        for i in range(70):
            put(os.path.join(gen, "ee", "fn_%04d.cpp" % i))
        for name in ("register_functions.cpp", "register_functions_part00.cpp"):
            put(os.path.join(gen, "ee", name))
        for name in ("vu1_compiled.cpp", "vu1_compiled_part00.cpp", "vu1_compiled_part01.cpp"):
            put(os.path.join(gen, "vu1", name))
        # made-up VU1 files: a definition, only a declaration / call, a mix with a vu1c_ function
        put(os.path.join(gen, "vu1", "vu1_compiled_part02.cpp"),
            "R vu1u_a(S &vu, int pc)\n{\n  return 0;\n}\n")
        put(os.path.join(gen, "vu1", "vu1_compiled_part03.cpp"),
            "R vu1u_b(S &vu, int pc);\nvoid f() {\n  x = vu1u_b(vu, 1);\n}\n")
        put(os.path.join(gen, "vu1", "vu1_compiled_part04.cpp"),
            "R vu1c_c(V &vu, int b)\n{\n  return 0;\n}\nR vu1u_d(S &vu)\n{\n  return 0;\n}\n")
        for name in ("ovl_mc.cpp", "sa_overlay_registry.cpp"):
            put(os.path.join(gen, "overlays", name))
        put(os.path.join(work, "kit", "src", "android", "pack_entry.cpp"))
        units = dp.plan_units(gen, w, os.path.join(work, "kit"), "abc")
        names = [u.name for u in units]
        check(len(units) == 3 + 2 + 1 + 2 + 6, "70 game files make 3 batches; VU1, overlays, tables and the entry are units of their own")
        check(names[:2] == ["vu1_compiled_part04", "vu1_compiled_part03"], "the VU1 parts start first")
        by = {u.name: u for u in units}
        o1 = sorted(n for n, u in by.items() if "-O1" in u.flags)
        check(o1 == ["vu1_compiled_part02"], "only a VU1 file that defines a vu1u_ function and no vu1c_ one gets -O1: " + str(o1))
        off = {u.name: u for u in dp.plan_units(gen, w, os.path.join(work, "kit"), "abc", light_vu1=False)}
        check(not any("-O1" in u.flags for u in off.values()), "light_vu1=False: every unit keeps the kit's -O2")
        check("-Dsa_overlays=sa_overlays_pack" in by["sa_overlay_registry"].flags, "the overlay registry's namespace is renamed")
        check("pch" in by["u0000"].flags and "pch" not in by["vu1_compiled_part00"].flags, "batches use the precompiled header, VU1 not")
        check('-DSA_PACK_ELF_SHA1="abc"' in by["pack_entry"].flags, "the entry carries the disc's checksum")

        dp.measure_work(units)
        check(by["u0000"].functions == 32 and by["register_functions"].functions == 0,
              "the progress counts the functions in a unit, not the tables")
        check(all(u.work > 0 for u in units), "every unit has a share of the work")

        put(os.path.join(work, "fake.py"), FAKE)
        log, pch = os.path.join(work, "compiled.txt"), (os.path.join(w, "pch"), "what is in it")
        put(pch[0])
        base = [sys.executable, os.path.join(work, "fake.py"), log]

        def compiled():
            lines = []
            for f in glob.glob(log + ".*"):
                lines += open(f).read().split()
                os.remove(f)
            return len(lines)

        dp.compile_all(units, base, pch, w, 4, 4000)
        check(compiled() == len(units), "a first build compiles every unit")
        dp.compile_all(units, base, pch, w, 4, 4000)
        check(compiled() == 0, "a second run compiles nothing")
        by["vu1_compiled_part02"].flags = []
        dp.compile_all(units, base, pch, w, 4, 4000)
        check(compiled() == 1, "a continued build recompiles the unit whose -O1 was switched off")
        by["vu1_compiled_part02"].flags = ["-O1"]
        dp.compile_all(units, base, pch, w, 4, 4000)
        check(compiled() == 1, "and again when -O1 is back")
        os.remove(os.path.join(w, "obj", "u0001.o"))
        put(os.path.join(gen, "ee", "fn_0000.cpp"), "changed")
        dp.compile_all(units, base, pch, w, 4, 4000)
        check(compiled() == 2, "a lost object and a changed source: those two units only")
        kept_checks(work, gen, w, units, base, pch, compiled)

        shutil.rmtree(os.path.join(w, "obj"))
        put(os.path.join(w, "pause"))
        t = threading.Thread(target=dp.compile_all, args=(units[:3], base, pch, w, 2, 4000), daemon=True)
        t.start()
        time.sleep(1.0)
        held = compiled()
        os.remove(os.path.join(w, "pause"))
        t.join(20)
        check(held == 0 and not t.is_alive() and compiled() == 3, "nothing starts while the pause file is there")

        put(os.path.join(gen, "overlays", "ovl_mc.cpp"), "boom")
        try:
            dp.compile_all(units, base, pch, w, 1, 100)
            check(False, "a failing compile stops the build")
        except SystemExit as e:
            check("ovl_mc" in str(e), "a failing compile stops the build and names the unit")

        lib = os.path.join(work, "lib.so")
        put(lib, "library")
        out = os.path.join(work, "out", "a.sapack")
        dp.write_pack(lib, out, {"abi": "1"})
        with zipfile.ZipFile(out) as z:
            info = json.loads(z.read("pack.json"))
            check(z.namelist() == ["pack.json", "libsa_game.so"] and info["size"] == 7 and info["format"] == dp.PACK_FORMAT
                  and info["abi"] == "1", "the pack: its description first, then the library")
        check(dp.codegen_flags('/c++ --target=a -DX=1 -DSA_PACK_ABI=\\"z\\" -DPS2X_SPLIT_RUNTIME=1 -DSA_ID_EXTRA=1u -Iinc -g -O2 -std=gnu++20 -c f.cpp')
              == ["--target=a", "-DX=1", "-O2", "-std=gnu++20"], "the kit keeps the code generation flags only")
        # the baseline: the kit keeps -march and -moutline-atomics, and the pack says which phones it runs on (pack.json "arch")
        flags = dp.codegen_flags("/c++ --target=aarch64-none-linux-android29 -march=armv8-a -moutline-atomics -O2 -c f.cpp")
        check(flags == ["--target=aarch64-none-linux-android29", "-march=armv8-a", "-moutline-atomics", "-O2"],
              "the kit keeps -march and -moutline-atomics: %s" % flags)
        check(dp.DEFAULT_MARCH == "armv8-a" and dp.flags_arch(flags) == "armv8.0", "the default baseline is ARMv8.0 (armv8-a)")
        check(dp.arch_name("armv8.2-a") == "armv8.2" and dp.arch_name("armv8.2-a+fp16") == "armv8.2"
              and dp.arch_name("armv8.4-a") == "armv8.4" and dp.arch_name(None) == "armv8.0", "arch_name: armv8-a / armv8.2-a / others")
        check(dp.flags_arch(["-march=armv8.2-a"]) == "armv8.2" and dp.flags_arch([]) == "armv8.0", "flags_arch reads the -march")
        dp.write_pack(lib, out, {"abi": "1", "arch": dp.flags_arch(flags)})
        with zipfile.ZipFile(out) as z:
            check(json.loads(z.read("pack.json"))["arch"] == "armv8.0", "pack.json names the baseline")
        check({"tools/%s.py" % n for n in ("device_pack", "recompile", "toolchain", "sa_paths", "progress")} <= set(dp.tool_modules(dp.KIT_SCRIPTS)),
              "the kit has the tools and what they import")
        game_checks()
        content_checks(work)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    print("device_pack_check:", "FAILED (%d)" % len(failures) if failures else "ok")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
