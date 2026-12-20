#!/usr/bin/env python3
"""recomplauncher.json and tools/recomplauncher.py: the two ticks of the setup screen (Vulkan, NVIDIA DLSS), what they build and
what they write; a PC without Python and Git. Made-up files, no network, no build.   python3 tests/tools/test_recomplauncher.py"""
import io
import json
import os
import ssl
import sys
import tempfile
import unittest
import urllib.error
import zipfile
from unittest import mock

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import deps  # noqa: E402
import fetch_url  # noqa: E402
import package_bundle as pb  # noqa: E402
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


class NothingInstalled(unittest.TestCase):
    """The Windows download on a PC with neither Python nor Git."""

    def script(self, name):
        with open(os.path.join(ROOT, name), "rb") as f:
            data = f.read()
        self.assertEqual(data.count(b"\n"), data.count(b"\r\n"), name + ": cmd needs CRLF")
        return data.decode("ascii")

    def test_the_carried_python_is_first(self):
        for name in ("recomplauncher.cmd", "start-windows.bat"):
            text = self.script(name)
            own = text.index(r"if exist python\python.exe python\python.exe -c")
            self.assertLess(own, text.index("\nif not defined PY python -c" if "recomp" in name else 'set "PY=python"\r'))
            for line in text.splitlines():
                if " tools\\" in line and ".py" in line and not line.startswith("rem"):
                    self.assertIn(r"%PY% -I -X utf8 tools", line)  # the embeddable Python reads no PYTHONUTF8
            self.assertNotIn("git-scm", text)

    def test_no_git_is_fine(self):
        home = tempfile.TemporaryDirectory()
        self.addCleanup(home.cleanup)
        iso = os.path.join(home.name, "a.iso")
        open(iso, "w").close()
        with mock.patch.object(rl.shutil, "which", return_value=None), mock.patch("sa_disc.check", return_value={"ok": True}), \
                mock.patch.object(rl, "run_build", return_value=0) as build, mock.patch("bundled.present", return_value=False):
            self.assertEqual(rl.prepare(iso, home.name, {}), 0)
        self.assertEqual(build.call_count, 1)

    def test_launcher_stamp_without_git(self):
        import freshness
        with mock.patch.object(freshness.subprocess, "run", side_effect=FileNotFoundError(2, "git")):
            self.assertEqual(freshness.head_commit(), "")

    def test_package(self):
        self.assertEqual(pb.lock_problems(), [])
        self.assertIn("lib-volk", pb.system_ids("windows"))  # the Vulkan tick needs no Git either
        raw = io.BytesIO()
        with zipfile.ZipFile(raw, "w") as z:
            for name in ("python.exe", "python314._pth", "LICENSE.txt"):
                z.writestr(name, name)
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "python.zip")
            with open(path, "wb") as f:
                f.write(raw.getvalue())
            with mock.patch.object(pb, "cached", return_value=path):
                names = [n for n, _, _ in pb.python_files(d)]
        self.assertEqual(sorted(names), ["python/LICENSE.txt", "python/python.exe", "python/python314._pth"])

    def test_certificate_windows_has_not_fetched_yet(self):
        with tempfile.TemporaryDirectory() as d:
            curl = os.path.join(d, "curl")
            with open(curl, "w") as f:
                f.write("#!/bin/sh\nfor url; do :; done\necho \"$url\"\n")
            os.chmod(curl, 0o755)
            refused = urllib.error.URLError(ssl.SSLCertVerificationError(1, "unable to get local issuer certificate"))
            with mock.patch("urllib.request.urlopen", side_effect=refused), mock.patch("builtins.print"):
                if os.name != "nt":
                    with mock.patch.object(fetch_url, "system_curl", return_value=curl), fetch_url.open_url("https://a.example/x") as r:
                        self.assertEqual((r.read(), r.headers["Content-Length"]), (b"https://a.example/x\n", "20"))
                with mock.patch.object(fetch_url, "system_curl", return_value=None), self.assertRaises(urllib.error.URLError):
                    fetch_url.open_url("https://a.example/x")
            with mock.patch("urllib.request.urlopen", side_effect=urllib.error.URLError("no network")), \
                    mock.patch.object(fetch_url, "system_curl", return_value=curl), self.assertRaises(urllib.error.URLError):
                fetch_url.open_url("https://a.example/x")


if __name__ == "__main__":
    unittest.main()
