#!/usr/bin/env python3
"""Hidden-run check of CJ's looks: haircuts, clothes and tattoos put on again and again with the memory full.

    python3 tools/dress_check.py --exe build/sa --iso SA.iso --data EMPTY_DIR [--port 48615] [--rounds 2] [--drive 10] [--before casino,bar,cheats]
                                 [--ini KEY=VALUE ...] [--env NAME=VALUE ...]

One game from the test save (outside). First what can take the "stay in memory" mark off CJ's own model: a walk into a casino
and a bar and out, and the pedestrian cheats (--before). Then every haircut in the barber's shop, the clothes in Binco, the tattoos, and all three mixed
at the wardrobe, with the names from the disc's own price list and the two script commands the shops use (0784 with the names' keys, 070D); every few pieces CJ
is sent across the map, so that the game has to make room. The shops' own menus are not used.
Reported: a game that ended or stopped, CJ's model without its mark. Exit 1 on any."""
import mmap
import os
import sys
import time
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamectl  # noqa: E402
from interior_check import TOUR, ask, fault, ped_cheats, visit  # noqa: E402

# place: (position and area, the sections of the price list)
PLACES = {"barber": ("411.6 -21.4 1001.8 2", ("Haircuts",)), "clothes": ("207.7 -109.0 1005.1 15", ("Clothes",)),
          "tattoo": ("-204.4 -26.5 1002.3 16", ("Tattoos",)), "wardrobe": ("2495 -1667 13.4", ("Clothes", "Haircuts", "Tattoos"))}
STREAM_INFO = 0x09F20000  # wideids::kStreamingInfo, 12 bytes a model, flags at +6
KEEP = 0x08


def price_list(iso):
    """{section: [(texture, model, body part)]} of the disc's shopping.dat"""
    with open(iso, "rb") as fh, mmap.mmap(fh.fileno(), 0, access=mmap.ACCESS_READ) as disc:
        at = disc.find(b"section prices")
        if at < 0:
            sys.exit("dress_check: no price list on the disc image")
        text = disc[at:disc.find(b"section shops", at)].decode("latin1")
    out, section = {}, ""
    for line in text.splitlines():
        w = line.split("#")[0].split()
        if w[:1] == ["section"]:
            section = w[1]
        elif section == "Tattoos" and len(w) > 4:
            out.setdefault(section, []).append((w[0], w[0], int(w[2])))
        elif section in ("Clothes", "Haircuts") and len(w) > 4:
            out.setdefault(section, []).append((w[0], w[2], int(w[3])))
    return out


def kept(g):
    """CJ's model has its mark"""
    return bool(int(ask(g, "peek 0x%x 1" % (STREAM_INFO + 6)).split()[1], 16) & KEEP)


def key(name):
    """The game's number for a name, as a script command takes it. The text command 087B has room for 15 letters, one garment has 16."""
    k = ~zlib.crc32(name.upper().encode()) & 0xFFFFFFFF
    return k - (1 << 32) if k >> 31 else k


def dress(g, name, pieces, every):
    where = PLACES[name][0]
    ask(g, "trainer tp " + where)
    time.sleep(6.0)
    for n, (texture, model, part) in enumerate(pieces):
        ask(g, "native 0784 0 %d %d %d" % (key(texture), key(model), part))
        answer = ask(g, "native 070D 0")
        time.sleep(0.4)
        why = fault(g) or ("" if "ok" in answer else "070D: " + answer)
        if why:
            return "%s (%d of %d): %s" % (texture, n + 1, len(pieces), why)
        if every and n % every == every - 1:
            ask(g, "trainer tp %.1f %.1f %.1f" % TOUR[n // every % len(TOUR)])
            time.sleep(5.0)
            ask(g, "trainer tp " + where)
            time.sleep(4.0)
    return ""


def main():
    ap = gamectl.hidden_parser(__doc__, 48615, keep=True)
    ap.add_argument("--rounds", type=int, default=2)
    ap.add_argument("--drive", type=int, default=10)
    ap.add_argument("--every", type=int, default=6, help="pieces between two jumps across the map")
    ap.add_argument("--before", default="casino,bar,cheats", help="doors of interior_check.py, or cheats")
    ap.add_argument("--only", default=",".join(PLACES))
    ap.add_argument("--ini", action="append", default=[])
    ap.add_argument("--env", action="append", default=[])
    a = ap.parse_args()
    goods = price_list(a.iso)
    env = dict(e.split("=", 1) for e in a.env)
    env["PS2X_HIDDEN_WINDOW"] = "1280x720"
    bad = []
    with gamectl.HiddenGame(a.exe, a.iso, a.data, a.port, env=env, keep=a.keep, prefix="dress_", save="outside", ini_lines=a.ini,
                            ini_env=True) as g:
        g.boot()
        g.run("trainer god 1", "trainer neverwanted 1", "trainer time 12 0 freeze")
        print("  mark at the start: %s" % kept(g), flush=True)
        steps = [("before: " + b, lambda b=b: ped_cheats(g) if b == "cheats" else visit(g, b, lambda _n: None)) for b in a.before.split(",") if b]
        steps += [("drive", lambda: [(ask(g, "trainer tp %.1f %.1f %.1f" % TOUR[n % len(TOUR)]), time.sleep(6.0)) for n in range(a.drive)] and "")]
        steps += [("round %d %s" % (n + 1, p), lambda p=p: dress(g, p, [x for s in PLACES[p][1] for x in goods[s]], a.every))
                  for n in range(a.rounds) for p in a.only.split(",")]
        for name, step in steps:
            why = step() or fault(g)
            mark = kept(g) if not why else None
            print("  %-22s %s%s" % (name, why or "ok", "" if why or mark else "; CJ's model HAS LOST ITS MARK"), flush=True)
            if why or not mark:
                bad.append("%s: %s" % (name, why or "mark lost"))
            if why:
                g.keep = True
                break
        print("limits:", ask(g, "limits")[:260], flush=True)
    print("dress_check: %s" % ("FAILED: " + "; ".join(bad) if bad else "ok (%s)" % ", ".join("%d %s" % (len(v), k) for k, v in goods.items())))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
