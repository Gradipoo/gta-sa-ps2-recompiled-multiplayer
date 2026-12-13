#!/usr/bin/env python3
"""Hidden-run check of map mods that add many text IPL files (docs/MODS_MAPS.md "More IPL files than the disc has"). Makes a small
mod of 20 IPL files, each with one placement copied from your own disc's LAE.IPL (moved 60 m up), starts the game and reads the two
tables the loader has for IPL files: no CINFO.BIN patches taken past the disc's 52 files, nothing written behind the 40 entity arrays,
and the player is on the street. No mod content is used or kept.

    python3 tools/mods_iplfiles_live.py --exe build/sa --iso DISC.iso --data DATA_DIR [--limit 90] [--port 48333]
    ... --no-guard     the same with SA_IPL_FILES=0: passes when the game reads past its tables (the fault is reproduced)
"""
import os
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402
import sa_disc  # noqa: E402
from mods_txdfile_live import made_up_mod, start_own  # noqa: E402

FILES = 20
DISC_FILES, ARRAY_PLACES = 52, 40
GP = 0x0066B0F0
FILE_NUMBER, ARRAY_COUNT, ARRAYS = GP + 0x1978, GP + 0x14BC, 0x00858410


def placements(iso, count):
    """`count` inst lines of the disc's LAE.IPL, 60 m higher and without a LOD."""
    image = sa_disc.IsoImage(iso)
    out, section = [], None
    for line in image.read_file(image.find("DATA/MAPS/LA/LAE.IPL")).decode("latin1").splitlines():
        f = [x.strip() for x in line.split("#")[0].split(",")]
        if len(f) == 1:
            section = None if f[0].lower() == "end" else f[0].lower() or section
        elif section == "inst" and len(f) == 11:
            out.append(", ".join(f[:5] + ["%.3f" % (float(f[5]) + 60.0)] + f[6:10] + ["-1"]))
    return out[:count]


def main():
    check = gamectl.Checks()
    a, g = made_up_mod(__doc__, 48333, "mods_iplfiles_", "SA_IPL_FILES", "Many IPL files",
                       lambda iso: {"zz_more%02d.ipl" % i: "inst\n%s\nend\n" % line for i, line in enumerate(placements(iso, FILES))})
    with g:
        start_own(g)
        t0 = time.time()

        def word(address):
            return struct.unpack("<I", bytes.fromhex("".join(g.send("peek 0x%x 4" % address, 60.0).split()[1:])))[0]

        player = g.wait_player(a.limit)
        time.sleep(5.0)
        fps = float(g.perf().get("game_fps", 0))
        number, arrays, behind = word(FILE_NUMBER), word(ARRAY_COUNT), [word(ARRAYS + 4 * (ARRAY_PLACES + i)) for i in range(8)]
        player = player and fps > 10 and " foot " in " %s " % g.send("ctx", 60.0)
        print("player=%s after %.0f s, game %.1f fps; CINFO.BIN file number %d, entity arrays %d, behind their table: %s"
              % (player, time.time() - t0, fps, number, arrays, " ".join("%x" % w for w in behind)), flush=True)
        check(arrays > ARRAY_PLACES, "the mod's files have placements: %d entity arrays, the game's table has %d places" % (arrays, ARRAY_PLACES))
        past, over = number > DISC_FILES, any(0x100000 <= w < 0x10000000 for w in behind)
        if a.no_guard:
            check(past and over, "without the guard both tables are used past their end (the fault is reproduced)")
        else:
            check(player, "the player is on the street")
            check(not past, "no CINFO.BIN patches for the mod's files")
            check(not over, "nothing written behind the table of entity arrays")
    sys.exit(bool(check.fails))


if __name__ == "__main__":
    main()
