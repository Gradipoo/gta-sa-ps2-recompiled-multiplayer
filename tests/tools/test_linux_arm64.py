#!/usr/bin/env python3
"""tools/toolchain.py and tools/deps.py on Linux: which processor level, library folder and library set each machine gets.

    python3 -m unittest discover -s tests/tools -v
"""
import os
import pathlib
import sys
import unittest
from unittest import mock

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2] / "tools"))
import deps  # noqa: E402
import toolchain as tc  # noqa: E402


class Linux(unittest.TestCase):
    def on(self, machine, maxsize=2 ** 63 - 1):
        """As if this were a Linux computer with that machine name and that Python (a 32-bit one has maxsize 2**31 - 1)."""
        for patch in (mock.patch.object(tc, "IS_MACOS", False), mock.patch.object(tc, "IS_WINDOWS", False),
                      mock.patch.object(tc.platform, "system", lambda: "Linux"),
                      mock.patch.object(tc.platform, "machine", lambda: machine), mock.patch.object(tc.sys, "maxsize", maxsize),
                      mock.patch.dict(os.environ, {"SA_CPU": ""})):
            patch.start()
            self.addCleanup(patch.stop)

    def test_arm64(self):
        self.on("aarch64")
        self.assertEqual(tc.cpu_level(), "ARM64")
        self.assertEqual(tc.linux_triplet(), "aarch64-linux-gnu")
        self.assertEqual(deps.this_platform(), "linux-arm64")

    def test_a_32_bit_system_on_an_arm64_kernel_is_refused(self):
        self.on("aarch64", 2 ** 31 - 1)
        self.assertIsNone(tc.cpu_level())
        self.assertIn("32-bit ARM", tc.cpu_unsupported_text())

    def test_armv7_is_refused(self):
        self.on("armv7l", 2 ** 31 - 1)
        self.assertIsNone(tc.cpu_level())

    def test_x64_is_as_before(self):
        self.on("x86_64")
        self.assertIn(tc.cpu_level(), ("AVX2", "AVX", "SSE4", None))
        self.assertEqual(tc.linux_triplet(), "x86_64-linux-gnu")
        self.assertEqual(deps.this_platform(), "linux")

    def test_only_arm64_takes_sse2neon(self):
        names = {p: [d["name"] for d in deps.declared(p)[0]] for p in ("linux", "linux-arm64", "appimage", "appimage-arm64")}
        for p in ("linux", "appimage"):
            self.assertNotIn("sse2neon", names[p])
            self.assertEqual(sorted(names[p] + ["sse2neon"]), sorted(names[p + "-arm64"]))


if __name__ == "__main__":
    unittest.main()
