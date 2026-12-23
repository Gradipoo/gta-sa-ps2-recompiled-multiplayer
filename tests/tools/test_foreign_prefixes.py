#!/usr/bin/env python3
"""tools/toolchain.py foreign_prefixes: the build with its own compiler (llvm-mingw on Windows) must not pick up headers
and libraries of MSYS2, Strawberry Perl, vcpkg or another MinGW (issue 11: `-isystem C:/msys64/mingw64/include`).

    python3 -m unittest discover -s tests/tools -v

A Mac cannot run the Windows build. The fake prefixes here are folders in a temporary directory shaped like those
installs; the CMake test (skipped without CMake 3.23+) configures a project that searches for a header only the fake
prefix holds, with the fake prefix's bin on PATH, which is how CMake finds such a prefix on Windows too.
"""
import io
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
import toolchain as tc  # noqa: E402

HEADER = "sa_fake_msys_only.h"


def make_file(path, text=""):
    Path(path).parent.mkdir(parents=True, exist_ok=True)
    Path(path).write_text(text)


class ForeignPrefixes(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="sa_prefix_")
        self.addCleanup(shutil.rmtree, self.tmp, True)
        t = self.tmp
        self.msys = os.path.join(t, "msys64", "mingw64")
        make_file(os.path.join(self.msys, "bin", "gcc.exe"))
        make_file(os.path.join(self.msys, "bin", "cmake"))
        make_file(os.path.join(self.msys, "include", HEADER))
        self.perl = os.path.join(t, "Strawberry", "c")
        make_file(os.path.join(self.perl, "bin", "gcc.exe"))
        self.mingw = os.path.join(t, "llvm-mingw")  # ours
        make_file(os.path.join(self.mingw, "bin", "clang.exe"))
        self.other = os.path.join(t, "SomeTool")  # a PATH folder with no compiler in it
        make_file(os.path.join(self.other, "bin", "tool.exe"))
        self.env = {"SystemDrive": t, "PATH": os.pathsep.join(os.path.join(p, "bin") for p in (self.mingw, self.msys, self.other))}

    def prefixes(self, **kw):
        return tc.foreign_prefixes(self.env, kw.get("cmake"), (self.mingw, os.path.join(self.tmp, "build-tools")))

    def test_msys2_on_path_is_listed_ours_is_not(self):
        got = self.prefixes()
        self.assertIn(self.msys.replace(os.sep, "/"), got)
        self.assertIn(self.perl.replace(os.sep, "/"), got)  # known place, not on PATH
        self.assertNotIn(self.mingw.replace(os.sep, "/"), got)
        self.assertNotIn(os.path.join(self.tmp, "SomeTool").replace(os.sep, "/"), got)

    def test_cmake_of_msys2_brings_its_prefix(self):
        self.env["PATH"] = os.path.join(self.mingw, "bin")  # not on PATH: only CMake's own place
        self.assertIn(self.msys.replace(os.sep, "/"), self.prefixes(cmake=os.path.join(self.msys, "bin", "cmake")))

    def test_downloaded_tools_are_never_ignored(self):
        own_cmake = os.path.join(self.tmp, "build-tools", "cmake-4", "bin", "cmake")
        make_file(own_cmake)
        self.assertNotIn(os.path.dirname(os.path.dirname(own_cmake)).replace(os.sep, "/"), self.prefixes(cmake=own_cmake))

    def test_defines_name_both_variables_and_nothing_when_clean(self):
        with redirect_stdout(io.StringIO()):
            defines = tc.foreign_prefix_defines(self.env, None, (self.mingw,))
            clean = tc.foreign_prefix_defines({"SystemDrive": os.path.join(self.tmp, "none"), "PATH": ""}, None)
        self.assertEqual([d.split("=")[0] for d in defines], ["-DCMAKE_IGNORE_PREFIX_PATH", "-DCMAKE_SYSTEM_IGNORE_PREFIX_PATH"])
        self.assertIn(self.msys.replace(os.sep, "/"), defines[0])
        self.assertEqual(clean, [])

    def test_windows_needs_cmake_with_the_ignore_variable(self):
        self.assertGreaterEqual(tc.MIN_CMAKE, (3, 21))
        if tc.IS_WINDOWS:
            self.assertGreaterEqual(tc.MIN_CMAKE, (3, 23))

    @unittest.skipUnless(shutil.which("cmake"), "no CMake here")
    def test_real_cmake_finds_the_header_without_and_not_with_the_defines(self):
        cmake = shutil.which("cmake")
        version = subprocess.run([cmake, "--version"], capture_output=True, text=True).stdout.split()[2]
        if tuple(int(n) for n in version.split("-")[0].split(".")[:2]) < (3, 23):
            self.skipTest("CMake older than 3.23")
        src = os.path.join(self.tmp, "proj")
        make_file(os.path.join(src, "CMakeLists.txt"),
              "cmake_minimum_required(VERSION 3.21)\nproject(p NONE)\n"
              "find_path(FOUND %s)\nmessage(STATUS \"RESULT=${FOUND}\")\n" % HEADER)

        def configure(extra, name=None):
            tree = os.path.join(self.tmp, name or "t%d" % len(extra))
            out = subprocess.run([cmake, "-S", src, "-B", tree, "-DCMAKE_SYSTEM_PREFIX_PATH=" + self.msys.replace(os.sep, "/")]
                                 + extra, capture_output=True, text=True)
            self.assertEqual(out.returncode, 0, out.stderr)
            return [l for l in out.stdout.splitlines() if "RESULT=" in l][0]
        self.assertIn(os.path.join("mingw64", "include"), configure([]).replace("/", os.sep))  # the problem
        with redirect_stdout(io.StringIO()):
            defines = tc.foreign_prefix_defines(dict(self.env, PATH=os.path.join(self.msys, "bin")), cmake,
                                                (self.mingw,))
        self.assertIn("NOTFOUND", configure(defines))  # the fix
        # an update over an old folder: the old tree's cache still holds the header's place until it is dropped
        self.assertIn(os.path.join("mingw64", "include"), configure(defines, "t0").replace("/", os.sep))
        with redirect_stdout(io.StringIO()):
            self.assertTrue(tc.drop_foreign_paths(os.path.join(self.tmp, "t0"), [self.msys.replace(os.sep, "/")]))
        self.assertIn("NOTFOUND", configure(defines, "t0"))
        with redirect_stdout(io.StringIO()): # and only once: the defines it was set up with are no reason
            self.assertFalse(tc.drop_foreign_paths(os.path.join(self.tmp, "t0"), [self.msys.replace(os.sep, "/")]))


if __name__ == "__main__":
    unittest.main()
