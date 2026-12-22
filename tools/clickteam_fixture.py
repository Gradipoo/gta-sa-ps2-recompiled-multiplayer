#!/usr/bin/env python3
"""Synthetic "Install Creator" installers for tools/mod_install_check.py (the format: src/core/mods/mod_clickteam.h). The
program part is only the two bytes "MZ" and filler; nothing here is a real installer or holds mod content."""
import bz2
import os
import random
import struct
import zlib

MAGIC = bytes((0x77, 0x77, 0x67, 0x54, 0x29, 0x48))


def pack_stream(data, method):
    if method == 0:
        return b"\0" + data
    if method == 2:
        return b"\2" + bz2.compress(data, 1)  # 100 kB blocks: a few of them for the big file
    level, strategy = {1: (9, zlib.Z_DEFAULT_STRATEGY), "stored": (0, zlib.Z_DEFAULT_STRATEGY), "fixed": (9, zlib.Z_FIXED)}[method]
    z = zlib.compressobj(level, zlib.DEFLATED, 15, 8, strategy)
    return b"\1" + z.compress(data) + z.flush()


def make_installer(files, lie=None):
    """files: [(name, data, method)]; lie: {name: (field, value)} overrides "size" / "offset" / "packed" in the table."""
    body, entries = b"", []
    for name, data, method in files:
        packed = pack_stream(data, method)
        row = {"size": len(data), "offset": len(body), "packed": len(packed)}
        if lie and name in lie:
            row[lie[name][0]] = lie[name][1]
        raw = name.encode("cp1252") + b"\0"
        e = bytearray(0x40) + raw
        struct.pack_into("<H", e, 0, len(e))
        struct.pack_into("<III", e, 0x18, row["size"], row["offset"], row["packed"])
        entries.append(bytes(e))
        body += packed
    table = struct.pack("<HH", len(entries), 0) + b"".join(entries)

    def block(ident, payload):
        return struct.pack("<HHI", ident, 1, len(payload)) + payload

    return (b"MZ" + b"\0" * 510 + MAGIC + block(0x1435, b"x" * 40) +
            block(0x143A, struct.pack("<I", len(table)) + pack_stream(table, 1)) + struct.pack("<HHI", 0x7F7F, 0, len(body)) + struct.pack("<I", 0) + body)  # the size leaves the 4 bytes out


def sample_files():
    """(name, data, method): every stream kind, with data that exercises long runs, matches and several bzip2 blocks."""
    r = random.Random(7)
    words = [bytes(r.randrange(256) for _ in range(r.randrange(1, 12))) for _ in range(300)]
    mixed = b"".join(r.choice(words) for _ in range(60000))
    runs = b"".join(bytes((r.randrange(4),)) * r.choice((1, 3, 4, 5, 200, 259, 260, 1000)) for _ in range(900))
    return [("data\\handling.cfg", b"; handling\n" * 3000, 1), ("data\\carcols.dat", mixed[:5000], "fixed"),
            ("data\\gta.dat", mixed[:70000], "stored"), ("models\\car.dff", mixed, 2), ("models\\car.txd", runs, 2),
            ("models\\gta3.img", b"VER2" + b"\0" * 4000, 2), ("text\\american.gxt", mixed[:900], 0),
            ("D3D9.dll", b"MZ not a mod file", 1), ("#WINDIR#\\system32\\x.dll", b"x", 1),
            ("Lies mich \u20ac.txt", b"read me", 1)]


def write_installers(out):
    """The fixtures into folder `out`; returns the folder."""
    os.makedirs(out, exist_ok=True)
    good = sample_files()
    cases = {"good.exe": make_installer(good),
             "slip.exe": make_installer([("data\\a.dat", b"a", 1), ("..\\evil.dat", b"b", 1)]),
             "dots.exe": make_installer([(".. \\evil.dat", b"b", 1)]),
             "absolute.exe": make_installer([("C:\\evil.dat", b"b", 1)]),
             "rooted.exe": make_installer([("\\evil.dat", b"b", 1)]),
             "outside.exe": make_installer([("data\\a.dat", b"aaaa", 1)], {"data\\a.dat": ("offset", 1 << 30)}),
             "huge.exe": make_installer([("data\\a.dat", b"aaaa", 1)], {"data\\a.dat": ("size", 0xFFFFFFF0)}),
             "bomb.exe": make_installer([("data\\a.dat", b"\0" * 100000, 2)], {"data\\a.dat": ("size", 100)}),
             "short.exe": make_installer([("data\\a.dat", b"abcd", 1)], {"data\\a.dat": ("size", 5)}),
             "elf.exe": make_installer([("data\\a.dat", b"\x7fELF....", 1)]),
             "notone.exe": b"MZ" + b"\0" * 4000}
    whole = cases["good.exe"]
    cases["cut.exe"] = whole[:len(whole) - 200]
    broken = bytearray(make_installer([("data\\a.dat", os.urandom(3000), 2)]))
    broken[-1500] ^= 0x55
    cases["corrupt.exe"] = bytes(broken)
    for name, data in cases.items():
        with open(os.path.join(out, name), "wb") as f:
            f.write(data)
    for name, data, _ in good:  # what good.exe must unpack to
        if name.startswith("#"):
            continue
        p = os.path.join(out, "expect", *name.replace("\\", "/").split("/"))
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "wb") as f:
            f.write(data)
    return out
