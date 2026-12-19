#!/usr/bin/env python3
"""tools/appimage/AppRun refuses a GNU libc older than 2.35 before it writes the data home."""
import os
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
APPRUN = os.path.join(REPO, "tools", "appimage", "AppRun")


@unittest.skipIf(os.name == "nt", "AppRun is Linux only")
class AppRunGlibc(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = os.path.realpath(self.tmp.name)
        self.appdir = os.path.join(self.root, "app")
        self.home = os.path.join(self.root, "home")
        self.bin = os.path.join(self.root, "bin")
        for d in (self.appdir, self.home, self.bin):
            os.makedirs(d)
        self.env = {"PATH": self.bin + os.pathsep + "/usr/bin:/bin", "HOME": self.home, "APPDIR": self.appdir}

    def stub(self, name, body):
        path = os.path.join(self.bin, name)
        with open(path, "w", encoding="utf-8") as f:
            f.write("#!/bin/sh\n" + body + "\n")
        os.chmod(path, 0o755)

    def run_apprun(self, *args):
        return subprocess.run(["/bin/sh", APPRUN] + list(args), env=self.env, capture_output=True, text=True, timeout=30)

    def test_old_glibc_is_refused_before_anything_is_written(self):
        self.stub("getconf", "echo 'glibc 2.31'")
        r = self.run_apprun("--check-deps")
        self.assertEqual(r.returncode, 1, r.stderr)
        self.assertIn("needs GNU libc (glibc) 2.35 or newer; this computer has glibc 2.31.", r.stderr)
        self.assertIn("Ubuntu 22.04+", r.stderr)
        self.assertEqual(os.listdir(self.home), [])
        self.assertEqual(os.listdir(self.appdir), [])

    def test_version_compare_is_numeric(self):
        for version in ("2.4", "2.9", "2.30", "2.34"):
            with self.subTest(version=version):
                self.stub("getconf", "echo 'glibc %s'" % version)
                r = self.run_apprun("--version")
                self.assertEqual(r.returncode, 1, r.stderr)
                self.assertIn("this computer has glibc %s." % version, r.stderr)
                self.assertEqual(os.listdir(self.home), [])

    def test_new_enough_glibc_passes_the_check(self):
        for version in ("2.35", "2.36", "3.0"):
            with self.subTest(version=version):
                self.stub("getconf", "echo 'glibc %s'" % version)
                r = self.run_apprun("--version")
                self.assertNotIn("needs GNU libc", r.stderr)
                self.assertIn("this AppImage is damaged", r.stdout)

    def test_ldd_is_used_when_getconf_has_no_answer(self):
        self.stub("getconf", "exit 1")
        self.stub("ldd", "echo 'ldd (Ubuntu GLIBC 2.31-0ubuntu9.9) 2.31'")
        r = self.run_apprun("--check-deps")
        self.assertEqual(r.returncode, 1, r.stderr)
        self.assertIn("this computer has glibc 2.31.", r.stderr)

    def test_unknown_libc_is_refused(self):
        self.stub("getconf", "exit 1")
        self.stub("ldd", "echo 'musl libc (x86_64)'")
        r = self.run_apprun("--check-deps")
        self.assertEqual(r.returncode, 1, r.stderr)
        self.assertIn("could not tell this computer's GNU libc (glibc) version", r.stderr)


if __name__ == "__main__":
    unittest.main()
