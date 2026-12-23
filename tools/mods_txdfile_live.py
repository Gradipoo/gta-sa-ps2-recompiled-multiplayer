#!/usr/bin/env python3
"""Hidden-run check of IDE lines that name a texture dictionary the game has no file for (docs/MODS_MAPS.md "Dictionary files the
game does not have"). Makes a small text-only mod from the names in your own disc's Los Santos IDE files: a `txdp` line gives every
one of their dictionaries the parent zz_no_such_txd, and `objs` lines give some disc models the dictionary zz_no_such_txd2. Without
the guard the game asks the disc for those dictionaries, the read fails for ever and it stays on "Error reading the disc"; with it
the player reaches the street and `mods report` names the dictionaries. No mod content is used or kept.

    python3 tools/mods_txdfile_live.py --exe build/sa --iso DISC.iso --data DATA_DIR [--limit 90] [--port 48331]
    ... --no-guard     the same with SA_MODS_TXD_GUARD=0: passes when the game does NOT reach the player (the fault is reproduced)
"""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402
import sa_disc  # noqa: E402

PARENT, MISSING = "zz_no_such_txd", "zz_no_such_txd2"


def ide_text(iso):
    """The mod's IDE file: (text, dictionaries, models)."""
    image = sa_disc.IsoImage(iso)
    txds, models = {}, []
    for path in sorted(e[0] for e in image.walk() if e[0].upper().startswith("DATA/MAPS/LA/") and e[0].upper().endswith(".IDE")):
        section = None
        for line in image.read_file(image.find(path)).decode("latin1").splitlines():
            line = line.split("#")[0].strip()
            if section is None or line.lower() == "end":
                section = line.lower() if line and line.lower() != "end" else None
            elif section == "objs" and line.count(",") >= 4:
                f = [x.strip() for x in line.split(",")]
                txds.setdefault(f[2].lower(), f[2])
                models.append(", ".join(f[:2] + [MISSING] + f[3:]))
    models = models[::7]
    text = "objs\n" + "\n".join(models) + "\nend\ntxdp\n" + "\n".join("%s, %s" % (t, PARENT) for t in txds.values()) + "\nend\n"
    return text, len(txds), len(models)


def made_up_mod(doc, port, prefix, switch, name, files):
    """(options, a hidden game not started yet) with one mod `name` of the made-up text files `files(iso)` = {file name: text};
    --no-guard sets `switch` to 0."""
    ap = gamectl.hidden_parser(doc, port, keep=True, save="outside")
    ap.add_argument("--limit", type=float, default=90.0, help="seconds for the player to be there (default 90)")
    ap.add_argument("--no-guard", action="store_true")
    a = ap.parse_args()
    if gamectl.available(a.port):
        sys.exit("port %d already answers: pick a free --port" % a.port)
    g = gamectl.HiddenGame(a.exe, a.iso, a.data, a.port, env={switch: "0"} if a.no_guard else None, keep=a.keep, prefix=prefix,
                           start=False, save=a.save)
    mod = os.path.join(g.data, "mods", name)
    os.makedirs(mod)
    for file, text in files(a.iso).items():
        with open(os.path.join(mod, file), "w") as fh:
            fh.write(text)
    return a, g


def start_own(g):
    """Starts `g` and makes sure that it is this game that answers (its run log lies in this run's folder)."""
    g.start()
    if not g.wait(600.0):
        sys.exit("game did not answer")
    if os.path.basename(g.work) not in g.send("runlog", 60.0):
        sys.exit("another game answers on port %d: this run proves nothing" % g.port)


def main():
    text, txds, models = "", 0, 0

    def files(iso):
        nonlocal text, txds, models
        text, txds, models = ide_text(iso)
        return {"zz_nofile.ide": text}

    check = gamectl.Checks()
    a, g = made_up_mod(__doc__, 48331, "mods_txdfile_", "SA_MODS_TXD_GUARD", "No such dictionary", files)
    print("mod: %d txdp lines, %d objs lines" % (txds, models), flush=True)
    with g:
        start_own(g)
        t0 = time.time()
        player = False
        while not player and time.time() - t0 < a.limit:  # a ped alone is not enough: the world must also run (the fault: below 1 fps)
            player = g.wait_player(max(1.0, a.limit - (time.time() - t0)))
            time.sleep(5.0)
            fps = float(g.perf().get("game_fps", 0))
            player = player and fps > 10 and " foot " in " %s " % g.send("ctx", 60.0)
        print("player=%s after %.0f s, game %.1f fps" % (player, time.time() - t0, fps), flush=True)
        guard = [r for r in g.send("mods report", 60.0).split(" ;; ") if "dictionar" in r and PARENT in r]
        if a.no_guard:
            check(not player, "without the guard the game does not reach the player (the fault is reproduced)")
        else:
            check(player, "the player is on the street")
            check(bool(guard), "`mods report` names the missing dictionaries: " + (guard[0].strip()[:200] if guard else "no such line"))
    sys.exit(bool(check.fails))


if __name__ == "__main__":
    main()
