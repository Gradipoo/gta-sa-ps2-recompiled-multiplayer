#!/usr/bin/env python3
"""Every "works / does not work" sentence in the docs carries the proof of how it was found (docs/compat_claims.json).

    python3 tools/claims_check.py            fail on a status row without proof (the merge gate "claims")
    python3 tools/claims_check.py --list     every row, its status, its proof kind
    python3 tools/claims_check.py --hashes   rows without an entry, with the hash to put into one

The rows covered (ENFORCED): the table under "## Packs" in docs/MOD_INDEX.md and the platform table in README.md. The "Result"
column of docs/MODS_COMPAT.md is listed as "no proof recorded" (a warning) until its rows get entries; nothing is made up.

An entry: id (SOURCE:first cell of the row), place, text_sha (hash of the row's text: change the sentence and the proof no
longer applies, the gate fails until someone re-proves it), status (works | in part | does not | not tested), proof (seen in game |
checked by tool | read in code | reported by a player | none), evidence (the command, the picture, the note, the player), version,
commit (where the proof was recorded), date. Rules: "works" needs "seen in game" or "reported by a player"; "none" is only for
"not tested". An entry whose version is not VERSION is listed "to check again" (a warning). Exit 0 / 1.
"""
import hashlib
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)

STATUS = ("works", "in part", "does not", "not tested")
PROOF = ("seen in game", "checked by tool", "read in code", "reported by a player", "none")
CLAIMS = os.path.join("docs", "compat_claims.json")
# source id -> (file, section heading that holds the table or None, header cell that starts it)
SOURCES = {
    "mod_index.packs": ("docs/MOD_INDEX.md", "## Packs", "Part"),
    "readme.platforms": ("README.md", None, "Platform"),
    "mods_compat": ("docs/MODS_COMPAT.md", None, "Mod"),
}
ENFORCED = ("mod_index.packs", "readme.platforms")


def cells(line):
    return [c.strip() for c in line.strip().strip("|").split("|")]


def clean(text):
    return re.sub(r"[`*]", "", text).strip()


def row_hash(cs):
    return hashlib.sha1(re.sub(r"\s+", " ", " | ".join(cs)).encode("utf-8")).hexdigest()[:12]


def table_rows(root, source):
    """-> [(id, first cell, row cells)] of the first table of `source` (after its section heading, if it has one)."""
    path, heading, head = SOURCES[source]
    try:
        with open(os.path.join(root, path), encoding="utf-8") as f:
            lines = f.read().splitlines()
    except OSError:
        return None
    i = 0
    if heading:
        while i < len(lines) and lines[i].strip() != heading:
            i += 1
    while i < len(lines) and not (lines[i].startswith("|") and clean(cells(lines[i])[0]) == head):
        i += 1
    out = []
    for ln in lines[i + 2:]:
        if not ln.startswith("|"):
            break
        cs = cells(ln)
        out.append(("%s:%s" % (source, clean(cs[0])), clean(cs[0]), cs))
    return out


def load(root):
    try:
        with open(os.path.join(root, CLAIMS), encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError) as e:
        return {"error": "%s: %s" % (CLAIMS, e)}


def check(root=ROOT):
    """-> (problems, warnings, rows) ; rows = [(id, status, proof or '')]"""
    problems, warnings, rows = [], [], []
    data = load(root)
    if "error" in data:
        return [data["error"]], [], []
    claims = {c.get("id"): c for c in data.get("claims", [])}
    try:
        with open(os.path.join(root, "VERSION"), encoding="utf-8") as f:
            version = f.read().strip()
    except OSError:
        version = ""
    seen = set()
    for source in SOURCES:
        tr = table_rows(root, source)
        if tr is None:
            if source in ENFORCED:
                problems.append("%s: the file %s is missing: its status rows cannot be checked" % (source, SOURCES[source][0]))
            continue
        if not tr and source in ENFORCED:
            problems.append("%s: no table found in %s (did it move? the check would pass on nothing)" % (source, SOURCES[source][0]))
        missing = []
        for cid, first, cs in tr:
            c = claims.get(cid)
            seen.add(cid)
            if not c:
                if source in ENFORCED:
                    problems.append("%s: no proof entry for \"%s\" (hash %s): add one to %s" % (cid, first, row_hash(cs), CLAIMS))
                else:
                    missing.append(first)
                rows.append((cid, "?", "no proof recorded"))
                continue
            st, pf = c.get("status"), c.get("proof")
            rows.append((cid, st, pf))
            if st not in STATUS:
                problems.append("%s: status %r is not one of %s" % (cid, st, "/".join(STATUS)))
            if pf not in PROOF:
                problems.append("%s: proof kind %r is not one of %s" % (cid, pf, " / ".join(PROOF)))
            if st == "works" and pf not in ("seen in game", "reported by a player"):
                problems.append("%s: \"works\" needs proof \"seen in game\" or \"reported by a player\", not %r" % (cid, pf))
            if pf == "none" and st != "not tested":
                problems.append("%s: proof \"none\" is only for \"not tested\" (status %r)" % (cid, st))
            if pf != "none" and not (c.get("evidence") or "").strip():
                problems.append("%s: no evidence (the command, the picture note, the player)" % cid)
            if not c.get("version") or not c.get("commit"):
                problems.append("%s: version and commit of the proof are missing" % cid)
            if c.get("text_sha") != row_hash(cs):
                problems.append("%s: the sentence changed since it was proven (hash %s, entry has %s): prove it again, then update the entry"
                                % (cid, row_hash(cs), c.get("text_sha")))
            if c.get("version") != version:
                warnings.append("%s: proven for %s, this is %s: to check again" % (cid, c.get("version"), version))
        if missing:
            warnings.append("%s: no proof recorded for %d row(s): %s" % (source, len(missing), ", ".join(missing[:6]) + (" ..." if len(missing) > 6 else "")))
    for cid in claims:
        if cid not in seen and cid.split(":")[0] in SOURCES:
            problems.append("%s: the entry belongs to a row that is no longer there (remove it, or the row was renamed)" % cid)
    return problems, warnings, rows


def main(argv=None):
    a = list(sys.argv[1:] if argv is None else argv)
    root = ROOT
    if "--root" in a:
        root = a[a.index("--root") + 1]
    problems, warnings, rows = check(root)
    if "--list" in a:
        for r in rows:
            print("%-60s %-10s %s" % (r[0][:60], r[1], r[2]))
    if "--hashes" in a:
        for source in ENFORCED:
            for cid, first, cs in table_rows(root, source) or []:
                print("%s  %s" % (row_hash(cs), cid))
    for w in warnings:
        print("warning: " + w)
    for p in problems:
        print("FAIL: " + p)
    if problems:
        print("claims_check: %d problem(s): a status sentence needs its proof (docs/compat_claims.json)" % len(problems))
        return 1
    print("claims_check: ok (%d row(s), %d warning(s))" % (len(rows), len(warnings)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
