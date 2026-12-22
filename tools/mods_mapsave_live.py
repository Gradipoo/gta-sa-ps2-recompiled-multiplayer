#!/usr/bin/env python3
"""Hidden-run check that a save made without map mods loads with one on (docs/MODS_MAPS.md "Saves and map mods"). Makes a small mod
from your own disc's LAN.IPL: one spray tag 0.6 m lower and eight placements more (copies of the first ones, 60 m up) in the middle of
the file. Loads the test save and reads: the log's "SAVE LOADED" line, where CJ stands, the number of spray tags, and the two
buildings the save hides (it names them by their place in the game's table). No mod content is used or kept.

    python3 tools/mods_mapsave_live.py --exe build/sa --iso DISC.iso --data DATA_DIR [--port 48335]
    ... --no-guard     the same with SA_MAPSAVE=0: passes when the game refuses the save (the fault is reproduced)
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402
import sa_disc  # noqa: E402
from mods_txdfile_live import made_up_mod, start_own  # noqa: E402

DISC_TAGS = 100
TAG_COUNT = 0x0066B0F0 + 0x144C
BUILDINGS, ENTITY_BYTES = 0x0066B920, 56
HIDDEN = {3592: 11078, 3774: 11272}  # place in the table -> model id of the buildings the test save hides
VISIBLE = 0x80


def lan_with_changes(iso):
    """The disc's LAN.IPL with one spray tag moved and eight new placements in the middle of its `inst` section."""
    image = sa_disc.IsoImage(iso)
    lines = image.read_file(image.find("DATA/MAPS/LA/LAN.IPL")).decode("latin1").splitlines()
    inst = [i for i, line in enumerate(lines) if len(line.split(",")) == 11]

    def lifted(line, by, lod=None):
        f = [x.strip() for x in line.split(",")]
        f[5] = "%.4f" % (float(f[5]) + by)
        return ", ".join(f[:10] + [f[10] if lod is None else lod])
    tag = next(i for i in inst if lines[i].split(",")[1].strip().lower().startswith("tag_"))
    lines[tag] = lifted(lines[tag], -0.6)
    middle = next(i for i in inst if i > tag)
    lines[middle:middle] = [lifted(lines[i], 60.0, "-1") for i in inst if i != tag][:8]
    return {"LAn.ipl": "\n".join(lines) + "\n"}


def main():
    check = gamectl.Checks()
    a, g = made_up_mod(__doc__, 48335, "mods_mapsave_", "SA_MAPSAVE", "A tag lower", lan_with_changes)
    with g:
        start_own(g)

        def peek(address, count=4):
            return bytes.fromhex("".join(g.send("peek 0x%x %d" % (address, count), 60.0).split()[1:]))

        def word(address):
            return struct.unpack("<I", peek(address))[0]

        foot = g.load_save()
        state, player, tags = g.save_state(), g.send("trainer status", 60.0), word(TAG_COUNT)
        print("save %s, %d spray tags on the map; %s" % (state, tags, player), flush=True)
        check(foot, "CJ is on foot")
        if a.no_guard:
            check(state == "refused", "without the guard the game refuses the save (the fault is reproduced)")
        else:
            check(tags == DISC_TAGS, "the map has the disc's %d spray tags" % DISC_TAGS)
            check(state == "loaded", "the save is loaded, not a new game")
            table = word(word(BUILDINGS))
            for place, model in HIDDEN.items():
                entity = peek(table + ENTITY_BYTES * place, ENTITY_BYTES)
                check(struct.unpack_from("<H", entity, 0x22)[0] == model and not entity[0x1C] & VISIBLE,
                      "building %d is still model %d, hidden by the save" % (place, model))
    sys.exit(bool(check.fails))


if __name__ == "__main__":
    main()
