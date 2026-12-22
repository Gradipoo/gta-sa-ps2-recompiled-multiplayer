"""Does this mod work? The launcher's answer: what the game wrote at its last start (<mods>/modresults.ini) while the mod is
unchanged since, else a careful guess from the file names. The same rules as src/core/mods/mod_status.h, which the game and the
launcher's C++ use (its header says what each chip means); tools/mods_parity_check.py compares the two. Used by tools/mods.py."""
import os
import stat
import zlib

RESULTS = "modresults.ini"
NOT_TRIED = ("not_tried", "first_start", 0, "")  # chip, why, {0}, {1}
CHIPS = {"not_tried", "works", "partly", "not_supported", "needs_access", "replaced", "no_files", "off"}
PLUGINS = {".asi", ".dll", ".exe", ".cleo"}
ARCHIVES = {".zip", ".7z", ".rar"}
SETTINGS = {".ini", ".json"}
# a file of these kinds can change the answer; not .ini / .sav / readmes: scripts and the mods menu write those themselves
COUNTS = {".dff", ".txd", ".col", ".ifp", ".png", ".tga", ".dds", ".bmp", ".ide", ".ipl", ".dat", ".cfg", ".zon", ".wav", ".mp3", ".ogg",
          ".fxt", ".gxt", ".sf", ".img", ".scm", ".lua", ".cs", ".cs3", ".cs4", ".csa", ".csi", ".cm"} | PLUGINS
PLAIN = {"", ".txt", ".md", ".nfo", ".rtf", ".doc", ".docx", ".pdf", ".url", ".html", ".htm", ".jpg", ".jpeg", ".gif", ".ico", ".lnk",
         ".db", ".diz", ".log", ".sav", ".unpacked"}
PERMISSIONS = ("cleo_globals", "cleo_any", "cleo_memory", "native_any")


def low(text):
    """Lower case, ASCII letters only (sa_util::lowerAscii)."""
    return text.encode("utf-8", "surrogateescape").lower().decode("utf-8", "surrogateescape")


def suffix(leaf):
    dot = leaf.rfind(".")
    return leaf[dot:] if dot >= 0 else ""


def counts_for_change(rel):
    parts = rel.split("/")
    if any(p.startswith(("_unpacked_", ".")) for p in parts[:-1]) or not parts[-1] or parts[-1].startswith("."):
        return False
    return parts[-1] in ("gtadat.txt", "loader.txt") or suffix(parts[-1]) in COUNTS


class Folder:
    """One mod's folder, file by file: its print (has it changed?) and what its names alone say."""

    def __init__(self):
        self.files = self.bytes = self.sum = 0
        self.useful = self.plugins = self.settings = 0
        self.archive = self.unknown = ""

    def add(self, rel, path):
        """rel: the path inside the mod, '/' between folders."""
        rel = low(rel)
        self._guess(rel.rsplit("/", 1)[-1])
        if not counts_for_change(rel):
            return
        try:
            st = os.stat(path)
        except OSError:
            return
        if stat.S_ISREG(st.st_mode):
            line = "%s|%d|%d" % (rel, st.st_size, st.st_mtime_ns // 10**9)
            self.sum += zlib.crc32(line.encode("utf-8", "surrogateescape"))
            self.bytes += st.st_size
            self.files += 1

    def print(self):
        return "%x-%x-%08x" % (self.files, self.bytes, self.sum & 0xFFFFFFFF)

    def _guess(self, leaf):
        e = suffix(leaf)
        if not leaf or leaf[0] == "." or leaf in ("mod.ini", "mod.toml", "mod.json", "preview.png", "icon.png") or leaf.startswith("readme"):
            return
        if e in PLUGINS:
            self.plugins += 1
        elif e in ARCHIVES:
            self.archive = min(self.archive or leaf, leaf)
        elif e in SETTINGS:
            self.settings += 1
        elif counts_for_change(leaf):
            self.useful += 1
        elif e not in PLAIN:
            self.unknown = min(self.unknown or leaf, leaf)

    def guess(self):
        if self.useful:
            return NOT_TRIED
        if self.plugins:
            return "not_supported", "plugin_only", 0, ""
        if self.archive:
            return "not_supported", "packed", 0, self.archive
        if self.settings:
            return NOT_TRIED
        if self.unknown:
            return "not_supported", "unknown_format", 0, self.unknown
        return "no_files", "no_files", 0, ""


def read_records(root):
    out, rec = {}, None
    try:
        with open(os.path.join(root, RESULTS), encoding="utf-8", errors="surrogateescape", newline="\n") as f:
            lines = f.read().split("\n")
    except OSError:
        return out
    for line in lines:
        line = line.strip(" \t\r\n\v\f")
        if not line or line[0] == ";":
            continue
        if line[0] == "[" and line[-1] == "]":
            rec = out[low(line[1:-1])] = {}
            continue
        key, sep, value = line.partition("=")
        if rec is not None and sep:
            rec[key] = value
    return out


def decide(rec, on, access, print_now, mod_on, guess):
    """(chip, why, n, name) to show. rec: the game's record of this mod or None; access: script access is allowed; mod_on(name): is
    that mod there and switched on."""
    if not on:
        return "off", "off", 0, ""
    chip = rec.get("chip", "") if rec else ""
    if not rec or not rec.get("files"):
        return guess
    if chip not in CHIPS:  # a newer game wrote it
        chip = "not_tried"
    why, name = rec.get("why", "first_start"), rec.get("name", "")
    access_matters = rec.get("scripts") == "1" and (rec.get("access") == "1") != access and not (chip == "works" and access)
    other_mod = (why == "all_replaced" and not mod_on(name)) or (why == "needs_mod" and mod_on(name))
    if rec["files"] != print_now or access_matters or other_mod:
        return guess if guess[0] != "not_tried" else ("not_tried", "changed", 0, "")
    n = rec.get("n", "0")
    return chip, why, int(n) if n.lstrip("-").isdigit() else 0, name
