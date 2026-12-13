#!/usr/bin/env python3
"""recomplauncher.json and tools/recomplauncher.py: the two ticks of the setup screen (Vulkan, NVIDIA DLSS), what they build and
what they write. Made-up files, no network, no build.   python3 tools/tests/recomplauncher_test.py"""
import json
import os
import sys
import tempfile
import unittest
from unittest import mock

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import deps  # noqa: E402
import recomplauncher as rl  # noqa: E402


class Ticks(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.home = tmp.name
        self.ini = os.path.join(self.home, "sa.ini")

    def write(self, name, text):
        path = os.path.join(self.home, *name.split("/"))
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)

    def text(self):
        if not os.path.isfile(self.ini):
            return []
        with open(self.ini, encoding="utf-8") as f:
            return f.read().splitlines()

    def sdk(self):
        for name in deps.STREAMLINE_GAME_DLLS:
            self.write("deps-nvidia/streamline/bin/x64/" + name, "x")
        self.write("deps-nvidia/streamline/version.txt", deps.STREAMLINE["version"] + " file sha256 x\n")

    def env(self, **ticks):
        env = {}
        ok = rl.graphics_env(self.home, env, rl.Progress(), ticks.get("vulkan", False), ticks.get("dlss", False))
        return ok, env

    def test_manifest(self):
        with open(os.path.join(ROOT, "recomplauncher.json"), encoding="utf-8") as f:
            options = {o["id"]: o for o in json.load(f)["prepare"]["options"]}
        self.assertEqual({i: o["args"] for i, o in options.items()}, {"vulkan": ["--vulkan"], "dlss": ["--dlss"]})
        self.assertFalse(options["vulkan"]["default"])
        self.assertTrue(options["dlss"]["license"]["url"].startswith("https://"))
        self.assertEqual(options["dlss"]["gpu"], "nvidia")
        self.assertTrue(all(o["os"] == ["windows"] for o in options.values()))

    def test_no_tick(self):
        self.assertEqual(self.env(), (True, {}))
        self.assertEqual(self.text(), [])

    def test_vulkan_first_build(self):
        self.write("sa.ini", "iso=C:\\a.iso\n")
        self.assertEqual(self.env(vulkan=True), (True, {"SA_RHI_VULKAN": "1"}))
        text = self.text()
        self.assertIn("display.renderer=1", text)
        self.assertIn("iso=C:\\a.iso", text)
        self.assertTrue(any(line.startswith("defaults.version=") for line in text))

    def test_tick_taken_back_before_the_first_build(self):
        self.env(vulkan=True)
        self.assertEqual(self.env(), (True, {}))
        self.assertIn("display.renderer=0", self.text())

    def test_update_keeps_the_choice_made_in_the_game(self):
        self.write("build_info.json", '{"rhi_vulkan": true, "streamline": false}')
        self.write("sa.ini", "defaults.version=5\ndisplay.renderer=0\n")
        for ticked in (True, False):
            self.assertEqual(self.env(vulkan=ticked), (True, {"SA_RHI_VULKAN": "1"}))
            self.assertEqual(self.text(), ["defaults.version=5", "display.renderer=0"])

    def test_vulkan_added_later(self):
        self.write("build_info.json", '{"rhi_vulkan": false, "streamline": false}')
        self.write("sa.ini", "defaults.version=4\ndisplay.renderer=0\ndisplay.scale=4\n")
        self.env(vulkan=True)
        self.assertEqual(self.text(), ["defaults.version=4", "display.scale=4", "display.renderer=1"])

    def test_dlss(self):
        self.sdk()
        with mock.patch.object(rl, "run_build", side_effect=AssertionError("downloaded again")):
            ok, env = self.env(dlss=True)
        self.assertTrue(ok)
        self.assertEqual(env, {"SA_RHI_VULKAN": "1", "SA_STREAMLINE": "1",
                               "SA_STREAMLINE_DIR": os.path.join(self.home, "deps-nvidia", "streamline")})
        self.assertIn("display.renderer=1", self.text())
        self.assertIn("display.upscaler=10", self.text())

    def test_dlss_download_failed(self):
        with mock.patch.object(rl, "run_build", return_value=1):
            self.assertFalse(self.env(dlss=True)[0])
        self.assertEqual(self.text(), [])

    def test_dlss_files_gone_without_the_tick(self):
        self.write("build_info.json", '{"rhi_vulkan": true, "streamline": true}')
        with mock.patch.object(rl, "run_build", side_effect=AssertionError("downloaded without the tick")):
            self.assertEqual(self.env(), (True, {"SA_RHI_VULKAN": "1", "SA_STREAMLINE": "0"}))

    def test_command_line(self):
        seen = []
        with mock.patch.object(rl, "prepare", side_effect=lambda *a: seen.append(a[3:]) or 0):
            for ticks in ([], ["--vulkan"], ["--dlss", "--vulkan"]):
                rl.main(["prepare", "--data=" + self.home] + ticks)
        self.assertEqual(seen, [(False, False), (True, False), (True, True)])
        with self.assertRaises(SystemExit):
            rl.main(["play", "--data=" + self.home, "--vulkan"])


if __name__ == "__main__":
    unittest.main()
