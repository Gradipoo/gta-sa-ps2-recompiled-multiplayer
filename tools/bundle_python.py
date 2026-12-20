#!/usr/bin/env python3
"""The Python a Windows release carries, so a player installs nothing: python.org's own Windows build of CPython, taken
from its NuGet package (the "python" package the Python Software Foundation publishes on nuget.org: a plain install
layout, python.exe + DLLs + Lib/, no installer, no ._pth file), pinned by version and SHA-256.

    python tools/bundle_python.py DIR     unpack it into DIR (e.g. build/launcher-dist/python), minus what the
                                          tools never use (pip, venv, tkinter, idle, tests, headers, import libs)

The launcher runs the tools with DIR/python.exe when python\\ sits next to GTASALauncher.exe (launcher/model/
tasks_tools.cpp findPython), and so do start-windows.bat and recomplauncher.cmd. Its licence (PSF) is DIR/LICENSE.txt.
Runs on any OS (CI: the Windows launcher workflow). The tools only use the standard library: nothing is pip-installed.
"""
import argparse
import os
import shutil
import sys
import urllib.request
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import filehash  # noqa: E402

VERSION = "3.13.17"
URL = "https://api.nuget.org/v3-flatcontainer/python/%s/python.%s.nupkg" % (VERSION, VERSION)
SHA256 = "dce409744b088f94c6e37ba41f8100c384c27e029e843237364c602d30d475e5"
# under the package's tools/: what the build and the launcher's tools never need
DROP_TOP = {"include", "libs"}
DROP_LIB = {"site-packages", "ensurepip", "venv", "idlelib", "tkinter", "turtledemo", "test", "pydoc_data",
            "lib2to3", "__phello__"}
DROP_DLLS = {"_tkinter.pyd", "tcl86t.dll", "tk86t.dll"}


def keep(rel):
    """rel: a path under tools/ in the package, with forward slashes."""
    parts = rel.split("/")
    if parts[0] in DROP_TOP or "__pycache__" in parts:
        return False
    if parts[0] == "Lib" and len(parts) > 1 and parts[1] in DROP_LIB:
        return False
    if parts[0] == "Lib" and len(parts) == 2 and parts[1] == "turtle.py":
        return False
    if parts[0] == "DLLs" and len(parts) == 2 and parts[1].lower() in DROP_DLLS:
        return False
    return True


def bundle(dest, cache=None):
    cache = cache or os.path.join(os.path.dirname(os.path.abspath(dest)), "python-%s.nupkg" % VERSION)
    if not (os.path.isfile(cache) and filehash.file_hash(cache) == SHA256):
        print("[python] downloading Python %s for Windows (%s)" % (VERSION, URL))
        os.makedirs(os.path.dirname(os.path.abspath(cache)), exist_ok=True)
        with urllib.request.urlopen(URL, timeout=120) as r, open(cache + ".part", "wb") as f:
            shutil.copyfileobj(r, f, 1 << 20)
        os.replace(cache + ".part", cache)
    digest = filehash.file_hash(cache)
    if digest != SHA256:
        os.remove(cache)
        sys.exit("[python] %s: SHA-256 %s, expected %s - the download changed or is damaged" % (URL, digest, SHA256))
    if os.path.isdir(dest):
        shutil.rmtree(dest)
    n = size = 0
    with zipfile.ZipFile(cache) as z:
        for info in z.infolist():
            name = info.filename
            if not name.startswith("tools/") or name.endswith("/") or ".." in name.split("/"):
                continue
            rel = name[len("tools/"):]
            if not keep(rel):
                continue
            out = os.path.join(dest, *rel.split("/"))
            os.makedirs(os.path.dirname(out), exist_ok=True)
            with z.open(info) as src, open(out, "wb") as f:
                shutil.copyfileobj(src, f, 1 << 20)
            n += 1
            size += info.file_size
    for need in ("python.exe", "LICENSE.txt", os.path.join("Lib", "os.py")):
        if not os.path.isfile(os.path.join(dest, need)):
            sys.exit("[python] %s is not in the package: the layout changed" % need)
    with open(os.path.join(dest, "VERSION.txt"), "w", encoding="utf-8") as f:
        f.write("CPython %s for Windows (x64), from %s, sha256 %s\n" % (VERSION, URL, SHA256))
    print("[python] Python %s: %d files, %.1f MB in %s" % (VERSION, n, size / 1e6, dest))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("dir", help="where to put it (python\\ next to GTASALauncher.exe)")
    a = ap.parse_args()
    bundle(os.path.abspath(a.dir))


if __name__ == "__main__":
    main()
