#!/usr/bin/env python3
"""What a story mission waits for, read from your own disc: look at it BEFORE a test plays the mission.

    python3 tools/mission_steps.py 17 --iso GAME.iso            the steps: conditions, places, texts, scenes, the end
    python3 tools/mission_steps.py 17 --iso GAME.iso --all      every command

The number is the one of `trainer quest list` (17 Drive-By). A line: offset in the mission, command, operands. $n is a global variable,
@n one of the mission's own; L_n a place in the mission, printed as a line of its own where something jumps to it. A condition is followed
by `else L_n`: where the mission goes while it is not so. A `loop` behind a jump goes back: what stands between is waited for.
Commands without a name in src/game/sa_cleo_opcodes.inc show their number. What it prints comes from the game: keep it out of the
repository. The first call reads the operand table out of the disc's program (a few seconds); it is kept in the temp folder."""
import argparse
import os
import re
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import cleo_survey  # noqa: E402
import sa_disc  # noqa: E402
import scm_convert as scm  # noqa: E402

GOTO, IF_FALSE, GOSUB = 0x0002, 0x004D, 0x0050
SCENES = {0x02E7: "START_CUTSCENE", 0x02E8: "GET_CUTSCENE_TIME", 0x02E9: "HAS_CUTSCENE_FINISHED"}  # not in the hand-written table
STEP = re.compile(r"^(IS_|HAS_|LOCATE_|DOES_|WAIT$|PRINT|LOAD_CUTSCENE|START_CUTSCENE|CLEAR_CUTSCENE|ANDOR|RETURN|TERMINATE|ADD_BLIP|CREATE_|"
                  r"LOAD_MISSION_AUDIO|PLAY_MISSION_AUDIO|FAIL|.*MISSION_PASSED|.*COORDINATES)")


def values(d, p, count_end):
    """the operands between two offsets as text, and the plain whole numbers among them by place"""
    out, whole = [], {}
    while p < count_end:
        t = d[p]
        if t == 0:
            break
        if 0x20 <= t < 0x7F:  # a text of 8 letters without a type in front
            out.append("'%s'" % d[p:p + 8].split(b"\0")[0].decode("latin1"))
            p += 8
            continue
        q = scm.operand(d, p)
        raw = d[p + 1:q]
        if t in (1, 4, 5):
            n = int.from_bytes(raw, "little", signed=True)
            whole[len(out)] = n
            out.append(str(n))
        elif t == 6:
            out.append("%.2f" % struct.unpack("<f", raw)[0])
        elif t in (2, 0x0A, 0x10):
            out.append("$%d" % struct.unpack("<H", raw)[0])
        elif t in (3, 0x0B, 0x11):
            out.append("@%d" % struct.unpack("<H", raw)[0])
        elif t in (9, 0x0E, 0x0F):
            out.append("'%s'" % (raw[1:] if t == 0x0E else raw).split(b"\0")[0].decode("latin1"))
        else:
            out.append(("$%d[]" if t in (7, 0x0C, 0x12) else "@%d[]") % struct.unpack_from("<H", raw)[0])
        p = q
    return out, whole


def listing(d, number, ops, conditions=()):
    """[(offset, id, negated, name, operands, jump target or None, is a condition)] of a mission, and the offset where decoding stopped (or None)"""
    offs = scm.parse_header(d)["mission_offsets"]
    if not 0 <= number < len(offs):
        raise scm.Bad("no mission %d: the file has %d" % (number, len(offs)))
    base = offs[number]
    end = min([o for o in offs if o > base] + [len(d)])
    p, rows = base, []
    while p < end:
        op = struct.unpack_from("<H", d, p)[0] & 0x7FFF if p + 2 <= end else None
        # a special one without a hand-written entry: how much follows it is not known (0x02E7-0x02E9 only fail inside a running game)
        if op not in ops or (ops[op]["cls"] == "Special" and op not in cleo_survey.NOT_IN_GAME):
            return rows, p - base
        try:
            q = p + cleo_survey.decode(d, p, op, ops)[0]
        except cleo_survey.Bad:
            return rows, p - base
        words, whole = ([], {}) if "r" in ops[op]["sig"] else values(d, p + 2, q)
        to = -whole[0] if op in (GOTO, IF_FALSE, GOSUB) and whole.get(0, 0) < 0 else None  # negative: from the mission's own start
        name = SCENES.get(op, ops[op]["name"])
        rows.append((p - base, op, bool(d[p + 1] & 0x80), name, words, to, op in conditions))
        p = q
    return rows, None


def show(rows, everything=False):
    marks, out = {r[5] for r in rows if r[5] is not None}, []
    for at, op, negated, name, words, to, cond in rows:
        if at in marks:
            out.append("L_%d:" % at)
        if not (everything or cond or to is not None or STEP.match(name)):
            continue
        if op == IF_FALSE and to is not None:
            line = "    else L_%d" % to
        elif to is not None:
            line = "  %s L_%d" % (name.lower(), to)
        else:
            line = "  %s%s %s" % ("NOT " if negated else "", name, " ".join(words))
        out.append("%6d%s%s" % (at, line.rstrip(), "   loop" if to is not None and to <= at and op != GOSUB else ""))
    return out


def operand_table(img):
    """path of the operand table (tools/cleo_arity.py) of this disc's program"""
    elf = img.find(sa_disc.ELF_NAME)
    if not elf:
        sys.exit("error: %s is not on this disc" % sa_disc.ELF_NAME)
    path = os.path.join(tempfile.gettempdir(), "sa_operands_%d.txt" % elf["size"])
    if not os.path.exists(path):
        with tempfile.TemporaryDirectory() as tmp:
            program, table = os.path.join(tmp, "game.elf"), os.path.join(tmp, "table.txt")
            with open(program, "wb") as f:
                f.write(img.read_file(elf))
            subprocess.run([sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), "cleo_arity.py"), program, table], check=True, stdout=subprocess.DEVNULL)
            with open(table) as f:
                text = f.read()
        with open(path + ".%d" % os.getpid(), "w") as f:
            f.write(text)
        os.replace(path + ".%d" % os.getpid(), path)
    return path


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("number", type=int)
    ap.add_argument("--iso", default=os.environ.get("SA_ISO"), help="the disc image (default: $SA_ISO)")
    ap.add_argument("--all", action="store_true", help="every command, not only the steps")
    a = ap.parse_args(argv)
    if not a.iso:
        ap.error("--iso or SA_ISO is needed")
    img = sa_disc.IsoImage(a.iso)
    script = img.find("DATA/SCRIPT/MAIN.SCM") or next((r for p, r in img.walk() if p.upper().endswith("/MAIN.SCM")), None)
    if not script:
        sys.exit("error: no MAIN.SCM on this disc")
    table = operand_table(img)
    with open(table) as f:
        conditions = {int(line.split()[0], 16) for line in f if not line.startswith("#") and "cond" in line.split()[2:]}
    try:
        rows, stop = listing(img.read_file(script), a.number, cleo_survey.add_arity(cleo_survey.load_table(), table), conditions)
    except scm.Bad as e:
        sys.exit("error: %s" % e)
    print("\n".join(show(rows, a.all)))
    if stop is not None:
        print("(not decoded from %d on: %d commands before it)" % (stop, len(rows)))
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
