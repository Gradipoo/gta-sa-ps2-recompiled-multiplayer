#!/usr/bin/env python3
"""Was this binary built from this tree? The one answer every live tool and tools/release_check.py share.

    python3 tools/freshness.py game [EXE] [--strict]         the game (build/build_info.json: inputs_hash, commit)
    python3 tools/freshness.py launcher [PATH] [--strict]    the launcher (build/launcher/launcher_info.json, written by tools/build.py --launcher)
    python3 tools/freshness.py apk PATH [--strict]           the Android app (PATH.build_info.json, written by tools/android.py build / apk)

A binary is CURRENT when the hash of what it is built from equals the tree's today (a commit that only changed docs does not
make it stale: both commits are printed), STALE when it differs, UNKNOWN when it carries no stamp (built before stamps existed).
A live check that runs a stale binary prints ONE loud line (guard()); with strict it stops with exit 1. UNKNOWN stops only in
strict. The environment variable SA_FRESH_STRICT=1 makes every tool strict (tools/release_check.py sets it for the checks it
starts). Exit 0 current, 1 stale / unknown (with --strict, or always for this command line tool), 2 usage.
"""
import hashlib
import json
import os
import subprocess
import sys
import time

TOOLS = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(TOOLS)
HERE = TOOLS
sys.path.insert(0, TOOLS)

# what the launcher is built from (launcher/ is its own CMake project; it includes the header-only src/util)
LAUNCHER_INPUTS = ["launcher", "src/util", "VERSION"]
# what the Android app is built from: the game's own inputs plus the app's
APK_INPUTS = ["CMakeLists.txt", "VERSION", "src", "game", "third_party", "android", "tools/android.py", "examples/mods/multiplayer-race", "modes"]
_SKIP_NAMES = {"__pycache__", ".git", ".DS_Store"}
_SKIP_EXT = (".md", ".pyc", ".orig", ".rej")


def files_of(root, paths):
    out = []
    for rel in paths:
        path = os.path.join(root, rel)
        if os.path.isfile(path):
            out.append(rel)
            continue
        for d, dirs, names in os.walk(path):
            dirs[:] = sorted(x for x in dirs if x not in _SKIP_NAMES)
            drel = os.path.relpath(d, root).replace(os.sep, "/")
            out += [drel + "/" + n for n in names if n not in _SKIP_NAMES and not n.lower().endswith(_SKIP_EXT)]
    return sorted(out)


def tree_hash(root, paths):
    """sha256 over the sorted relative paths and the contents (line endings normalised) of the files below `paths`."""
    h = hashlib.sha256()
    for rel in files_of(root, paths):
        try:
            with open(os.path.join(root, rel), "rb") as f:
                data = f.read().replace(b"\r\n", b"\n")
        except OSError:
            continue
        h.update(rel.encode() + b"\0" + data + b"\0")
    return h.hexdigest()


def head_commit(root=None):
    try:
        r = subprocess.run(["git", "-C", root or ROOT, "rev-parse", "HEAD"], capture_output=True, text=True)
    except OSError:  # no git: the Windows download needs none
        return ""
    return r.stdout.strip() if r.returncode == 0 else ""


def record_stamp(path, kind, root=None, paths=None, extra=None):
    """The build's own record, next to the binary: what it was made from."""
    root = root or ROOT
    info = {"kind": kind, "commit": head_commit(root), "inputs_hash": tree_hash(root, paths or []), "time": int(time.time())}
    try:
        with open(os.path.join(root, "VERSION"), encoding="utf-8") as f:
            info["version"] = f.read().strip()
    except OSError:
        pass
    info.update(extra or {})
    with open(path, "w", encoding="utf-8") as f:
        json.dump(info, f, indent=1)
    return info


def stamp_verdict(info, now_hash, tree_commit, what="binary", hash_key="inputs_hash"):
    """-> {"status": current|stale|unknown, "detail": str, "built_commit", "tree_commit"} from a stamp (None = no stamp)."""
    if not info or not info.get(hash_key):
        return {"status": "unknown", "detail": "the %s carries no stamp (built before stamps existed): build it again" % what,
                "built_commit": (info or {}).get("commit", ""), "tree_commit": tree_commit}
    built = info.get("commit", "")
    if info[hash_key] != now_hash:
        return {"status": "stale", "detail": "the %s was built from %s, not from this tree (HEAD %s, inputs differ): build it again"
                % (what, built[:10] or "?", tree_commit[:10] or "?"), "built_commit": built, "tree_commit": tree_commit}
    note = "" if built == tree_commit else " (built at %s, HEAD %s: the inputs are the same)" % (built[:10] or "?", tree_commit[:10] or "?")
    return {"status": "current", "detail": "the %s is built from this tree%s" % (what, note), "built_commit": built, "tree_commit": tree_commit}


def stamp_of(path):
    if not os.path.isfile(path):
        return None
    with open(path, encoding="utf-8") as f:
        text = f.read()
    try:
        return json.loads(text)
    except ValueError:
        return None


def game_info_path(exe=None, root=None):
    try:
        import toolchain as tc
        exe = exe or tc.SA_EXE
        base = tc.BUILD
    except Exception:
        base = os.path.join(root or ROOT, "build")
        exe = exe or os.path.join(base, "sa")
    if os.path.abspath(exe).startswith(os.path.abspath(base) + os.sep):
        return os.path.join(base, "build_info.json")
    return os.path.join(os.path.dirname(os.path.abspath(exe)), "build_info.json")


def check(kind, path=None, root=None, info_path=None):
    """The state of one binary: kind game | launcher | apk. A missing binary is state "missing"."""
    root = root or ROOT
    commit = head_commit(root)
    if kind == "game":
        import toolchain as tc
        exe = path or (tc.SA_EXE if root == ROOT else os.path.join(root, "build", "sa"))
        tree = tc.game_inputs_hash(root, cache=(root == ROOT))
        ip = info_path or game_info_path(exe, root)
        what = "game " + os.path.basename(exe)
    elif kind == "launcher":
        exe = path or launcher_in_root(root)
        ip = info_path or launcher_info_path(exe, root)
        tree, what = tree_hash(root, LAUNCHER_INPUTS), "launcher"
    elif kind == "apk":
        exe = path
        ip = info_path or (exe + ".build_info.json")
        tree, what = tree_hash(root, APK_INPUTS), "APK"
    else:
        raise ValueError(kind)
    if not exe or not os.path.exists(exe):
        return {"status": "missing", "detail": "no %s at %s" % (what, exe), "built_commit": "", "tree_commit": commit, "path": exe}
    r = stamp_verdict(stamp_of(ip), tree, commit, what)
    r["path"] = exe
    return r


def launcher_info_path(exe, root=None):
    """launcher_info.json next to the launcher when there is one, else in the build's launcher folder (the app itself sits in
    the repository root, where a stray file would make the tree dirty)."""
    near = os.path.join(os.path.dirname(os.path.abspath(exe)), "launcher_info.json")
    if os.path.isfile(near):
        return near
    try:
        import toolchain as tc
        base = tc.BUILD
    except Exception:
        base = os.path.join(root or ROOT, "build")
    return os.path.join(base, "launcher", "launcher_info.json")


def launcher_in_root(root=None):
    root = root or ROOT
    for n in ("GTASALauncher.app", "GTASALauncher", "GTASALauncher.exe"):
        if os.path.exists(os.path.join(root, n)):
            return os.path.join(root, n)
    return os.path.join(root, "GTASALauncher")


def strict_default():
    return os.environ.get("SA_FRESH_STRICT", "") not in ("", "0")


def guard(kind, path=None, strict=None, root=None, out=print, info_path=None):
    """What the live tools call before they start a binary. Prints one loud line when it is stale; exits 1 when `strict`
    (default: SA_FRESH_STRICT) and it is stale / unstamped / missing. -> the state."""
    strict = strict_default() if strict is None else strict
    try:
        r = check(kind, path, root, info_path)
    except Exception as e:  # a tree without the build tools: say so, do not guess
        r = {"status": "unknown", "detail": "freshness not checked (%s)" % e}
    bad = r["status"] in ("stale", "unknown", "missing")
    if r["status"] == "stale" or (strict and bad):
        out("*** %s BINARY: %s%s ***" % ("STALE" if r["status"] == "stale" else r["status"].upper(), r["detail"],
                                         "; refusing (strict)" if strict else "; this run proves nothing about the tree"))
    if strict and bad:
        sys.exit(1)
    return r


def main(argv=None):
    a = list(sys.argv[1:] if argv is None else argv)
    strict = "--strict" in a
    a = [x for x in a if x != "--strict"]
    if not a or a[0] not in ("game", "launcher", "apk") or (a[0] == "apk" and len(a) < 2):
        print(__doc__)
        return 2
    r = check(a[0], a[1] if len(a) > 1 else None)
    print("%s: %s" % (r["status"], r["detail"]))
    return 0 if r["status"] == "current" else 1


if __name__ == "__main__":
    sys.exit(main())
