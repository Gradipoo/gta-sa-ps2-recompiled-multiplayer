"""FreeBSD in tools/toolchain.py (docs/FREEBSD.md), without one: the CPU level from the boot messages, a package for every
dependency, and nothing of it on the other systems."""
import os
import sys
import unittest
from unittest import mock

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import toolchain as tc  # noqa: E402

BOOT = """CPU: Example CPU (3000.00-MHz K8-class CPU)
  Features=0xbfebfbff<FPU,VME,SSE,SSE2>
  Features2=0x7ffafbff<SSE3,SSSE3,FMA,SSE4.1,SSE4.2,AVX>
  Structured Extended Features=0x27ab<FSGSBASE,BMI1,AVX2,SMEP,BMI2>
"""


class FreeBSD(unittest.TestCase):
    def features(self, text):
        with mock.patch.object(tc, "open", mock.mock_open(read_data=text), create=True):
            return tc._freebsd_cpu_features()

    def test_cpu(self):
        self.assertEqual(self.features(BOOT), {"sse4.2", "avx", "avx2"})
        self.assertEqual(self.features(BOOT.replace("AVX2,", "")), {"sse4.2", "avx"})
        self.assertIsNone(self.features("nothing"))
        self.assertIsNone(tc._freebsd_cpu_features("/nonexistent/dmesg.boot"))

    def test_packages(self):
        for label, _, packages in tc.LINUX_DEPS + tc.LAUNCHER_LINUX_DEPS:
            self.assertEqual(len(packages), len(tc.PACKAGE_MANAGERS), label)
        with mock.patch.object(tc, "IS_FREEBSD", True):
            self.assertEqual(tc._linux_family(), 3)
            self.assertEqual(tc.linux_install_command(["git"]), ["sudo", "pkg", "install", "git"])

    def test_compiler_folders(self):
        for freebsd in (False, True):
            asked = []
            with mock.patch.object(tc, "IS_FREEBSD", freebsd), mock.patch.object(tc, "bundled_tools", lambda: None), \
                    mock.patch.object(tc.glob, "glob", lambda p: asked.append(p) or []), \
                    mock.patch.object(tc, "_which", lambda *a, **k: None):
                tc._linux_llvm_bin({"PATH": ""})
            self.assertEqual(any(p.startswith("/usr/local") for p in asked), freebsd)


if __name__ == "__main__":
    unittest.main()
