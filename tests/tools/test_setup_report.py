#!/usr/bin/env python3
"""tools/setup_report.py and the start scripts' failure path (docs/REPORTING.md "Setup stopped before there is a launcher").

    python3 -m unittest discover -s tests/tools -v

The scripts run in a temporary copy of the repository whose tools/build.py is a stub that fails the way a compiler does, so
a Mac can show what a player sees. start-windows.bat cannot run here: its text is checked (Windows line endings, the same
calls). Nothing is sent anywhere; everything stays in a temporary folder.
"""
import contextlib
import getpass
import io
import os
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path
from unittest import mock

REPO = str(Path(__file__).resolve().parents[2])
sys.path.insert(0, os.path.join(REPO, "tools"))
import setup_report as sr  # noqa: E402
import toolchain as tc  # noqa: E402

ERROR_LOG = """[1/9] Building CXX object a.o
[2/9] Building CXX object b.o
FAILED: b.o
/usr/bin/clang++ -c b.cpp -o b.o
%(home)s/sa/launcher/b.cpp:12:5: error: use of undeclared identifier 'frobnicate'
    frobnicate();
    ^
1 error generated.
ninja: build stopped: subcommand failed.
"""


class FirstError(unittest.TestCase):
    def test_the_compiler_line_not_the_failed_line(self):
        lines = ERROR_LOG.splitlines()
        index, block = sr.first_error(lines)
        self.assertIn("undeclared identifier", lines[index])
        self.assertNotIn("FAILED: b.o", block[0] if len(block) == 1 else "")

    def test_falls_back_to_failed_and_none(self):
        self.assertEqual(sr.first_error(["[1/2] x", "FAILED: x.o", "boom"])[0], 1)
        self.assertIsNone(sr.first_error(["all fine", "done"]))

    def test_old_logs_are_not_blamed(self):
        with tempfile.TemporaryDirectory() as d:
            log = os.path.join(d, "build_launcher.log")
            with open(log, "w") as f:
                f.write("x")
            self.assertEqual(sr.newest_log(d), log)
            old = time.time() - 3 * 86400
            os.utime(log, (old, old))
            self.assertIsNone(sr.newest_log(d))


class SteamOS(unittest.TestCase):
    def test_detection_reads_os_release(self):
        with tempfile.TemporaryDirectory() as d:
            for text, want in (('NAME="SteamOS"\nID=steamos\nID_LIKE=arch\n', True), ("ID=ubuntu\nID_LIKE=debian\n", False),
                               ('ID="arch"\n', False)):
                path = os.path.join(d, "os-release")
                with open(path, "w") as f:
                    f.write(text)
                self.assertEqual(tc.steamos(path), want, text)
            self.assertFalse(tc.steamos(os.path.join(d, "missing")))

    def test_the_text_names_the_recipe_and_no_pacman_line(self):
        self.assertIn("docs/LINUX.md", tc.STEAMOS_TEXT)
        self.assertIn("distrobox", tc.STEAMOS_TEXT)
        self.assertNotIn("pacman -S", tc.STEAMOS_TEXT)

    def test_install_deps_gives_the_advice_and_runs_no_package_manager(self):
        import build
        with tempfile.TemporaryDirectory() as d:
            release = os.path.join(d, "os-release")
            with open(release, "w") as f:
                f.write("ID=steamos\nID_LIKE=arch\n")
            with mock.patch.dict(os.environ, SA_OS_RELEASE=release), mock.patch.object(tc, "IS_WINDOWS", False), \
                    mock.patch.object(tc, "IS_MACOS", False), mock.patch.object(build.subprocess, "call") as call, \
                    mock.patch.object(tc, "linux_missing", lambda *a, **k: [("cmake", "cmake")]), \
                    contextlib.redirect_stdout(io.StringIO()), self.assertRaises(SystemExit) as stopped:
                build.install_deps({})
        self.assertIn(tc.STEAMOS_TEXT, str(stopped.exception.code))
        call.assert_not_called()


class UnknownLinux(unittest.TestCase):
    def test_only_a_known_system_gets_a_package_command(self):
        import linux_packages
        with tempfile.TemporaryDirectory() as d:
            release = os.path.join(d, "os-release")
            with mock.patch.dict(os.environ, SA_OS_RELEASE=release), mock.patch.object(tc, "IS_MACOS", False), \
                    mock.patch.object(tc, "IS_FREEBSD", False), mock.patch.object(tc, "DEBIAN_VERSION", release + ".none"), \
                    mock.patch.object(linux_packages.sys, "platform", "linux"), \
                    mock.patch.object(linux_packages.os.path, "isfile", lambda p: False):
                for text, want in (("ID=debian\n", 0), ("ID=linuxmint\nID_LIKE=\"ubuntu debian\"\n", 0), ("ID=fedora\n", 1),
                                   ("ID=nobara\nID_LIKE=\"rhel centos fedora\"\n", 1), ("ID=cachyos\nID_LIKE=arch\n", 2),
                                   ("ID=\"opensuse-tumbleweed\"\nID_LIKE=\"opensuse suse\"\n", None), ("ID=alpine\n", None)):
                    with open(release, "w") as f:
                        f.write(text)
                    self.assertEqual(tc._linux_family(), want, text)
                    with mock.patch.object(linux_packages, "open", mock.mock_open(read_data=text), create=True):
                        self.assertEqual(linux_packages.family(), want, text)  # the copy that runs as root
                out = io.StringIO()  # the last one: Alpine
                with mock.patch.object(tc, "bundled_tools", lambda: None), mock.patch.object(tc, "_which", lambda *a: None), \
                        contextlib.redirect_stdout(out):
                    self.assertEqual(tc.linux_packages_command(tc.linux_missing({}, tc.LAUNCHER_LINUX_DEPS)), [])
                    self.assertFalse(tc.check_linux_deps({}, tc.LAUNCHER_LINUX_DEPS))
        self.assertIn("libvulkan-dev", out.getvalue())
        self.assertIn("AppImage", out.getvalue())
        self.assertNotIn("sudo", out.getvalue())


class FailedCMake(unittest.TestCase):
    def test_cmake_error_far_above_the_end_is_shown_with_its_message(self):
        with tempfile.TemporaryDirectory() as d:
            log = os.path.join(d, "build.log")
            with open(log, "w") as f:
                f.write("CMake Error at x.cmake:3:\n  the reason\n\nunrelated\n" + "".join("line %d\n" % i for i in range(40)))
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                tc.show_failure(log)
        self.assertIn("CMake Error at x.cmake:3:\n  the reason", out.getvalue())
        self.assertIn("line 39", out.getvalue())
        self.assertNotIn("unrelated", out.getvalue())
        self.assertTrue(tc._INTERESTING.search("CMake Error at x.cmake:3:"))

    def configure(self, codes, set_up_before):
        """configure() of a scratch tree whose cmake runs end with `codes`: (the command lines, stopped with an error)."""
        commands = []

        def run(cmd, log, title, env=None):
            commands.append(cmd)
            return codes[len(commands) - 1]
        with tempfile.TemporaryDirectory() as d:
            if set_up_before:
                for name, text in (("build.ninja", ""), ("CMakeCache.txt", "SA_GENERATED_DIR:PATH=/gen\n"
                                   "PS2X_LTO:STRING=THIN\nOTHER_LIB:PATH=/old\n")):
                    with open(os.path.join(d, name), "w") as f:
                        f.write(text)
            import bundled
            stubs = dict(run_with_progress=run, check_cpu=lambda: "AVX2", bundled_tools=lambda: None, BUILD=d,
                         IS_MACOS=False, python_changed=lambda b: False, stale_tools=lambda b: False,
                         compiler_defines=lambda env: [], ccache_defines=lambda: [], python_defines=lambda: [],
                         deps_defines=lambda **k: [], show_failure=lambda log: None, stage=lambda *a: None)
            stopped = False
            with mock.patch.multiple(tc, **stubs), mock.patch.object(bundled, "outdated", lambda *a: False), \
                    contextlib.redirect_stdout(io.StringIO()):
                try:
                    tc.configure({}, force=True, build_dir=d)
                except SystemExit:
                    stopped = True
        return commands, stopped

    def test_a_failed_reconfigure_runs_once_more_without_the_cache(self):
        commands, stopped = self.configure([1, 0], True)
        self.assertEqual((len(commands), stopped), (2, False))
        self.assertIn("-DSA_GENERATED_DIR=/gen", commands[1])
        self.assertIn("-DPS2X_LTO=THIN", commands[1])
        self.assertNotIn("-DOTHER_LIB=/old", commands[1])
        self.assertEqual([len(r[0]) for r in (self.configure([1, 1], True), self.configure([1], False))], [2, 1])

    def test_a_failed_rerun_inside_the_build_sets_the_tree_up_and_builds_again(self):
        with tempfile.TemporaryDirectory() as d:
            mark = os.path.join(d, "ran")
            ninja = ("import os, sys\nif not os.path.exists(%r):\n open(%r, 'w').close()\n "
                     "sys.exit(\"ninja: error: rebuilding 'build.ninja': subcommand failed\")" % (mark, mark))
            with mock.patch.object(tc, "BUILD", d), mock.patch.object(tc, "resolve", lambda cmd, env: [sys.executable, "-c", ninja]), \
                    mock.patch.object(tc, "configure") as configure, contextlib.redirect_stdout(io.StringIO()):
                self.assertTrue(tc.cmake_build(None, "x", "build.log"))
        configure.assert_called_once_with(None, build_dir=tc.BUILD_DIR, afresh=True)


class Scripts(unittest.TestCase):
    def test_steamos_stops_with_the_recipe_only_without_a_compiler(self):
        def check(text, compiler):
            with tempfile.TemporaryDirectory() as tmp:
                release = os.path.join(tmp, "os-release")
                with open(release, "w") as f:
                    f.write(text)
                out = io.StringIO()
                with mock.patch.dict(os.environ, SA_OS_RELEASE=release), contextlib.redirect_stdout(out), \
                        mock.patch.object(sr.shutil, "which", lambda name: "/usr/bin/" + name if compiler else None):
                    return sr.main(["--check-platform"]), out.getvalue()
        code, out = check("ID=steamos\nID_LIKE=arch\n", False)
        self.assertEqual(code, 3)
        self.assertIn("distrobox", out)
        self.assertNotIn("sudo pacman", out)
        self.assertEqual(check("ID=steamos\n", True), (0, ""))  # an unlocked Deck goes on
        self.assertEqual(check("ID=ubuntu\n", False), (0, ""))
        with open(os.path.join(REPO, "start.sh"), encoding="utf-8") as f:
            script = f.read()
        self.assertLess(script.index("--check-platform || exit 1"), script.index('python3 "$GAME_SCRIPT"'))

    def test_windows_script_never_reads_path_inside_brackets(self):
        # issue 4: cmd fills %PATH% in while it reads a whole ( ) block; a quoted "C:\\Program Files (x86)\\..." there ends it
        depth = 0
        for number, line in enumerate(Path(REPO, "start-windows.bat").read_text(encoding="utf-8").splitlines(), 1):
            code = line.strip()
            if code.lower().startswith("rem "):
                continue
            if code.startswith(")"):
                depth -= 1
            self.assertFalse(depth > 0 and "%path%" in code.lower(), "line %d reads %%PATH%% inside brackets" % number)
            if code.endswith("("):
                depth += 1
        self.assertEqual(depth, 0)

    def test_windows_script_keeps_crlf_and_calls_the_report(self):
        with open(os.path.join(REPO, "start-windows.bat"), "rb") as f:
            data = f.read()
        self.assertEqual(data.count(b"\n"), data.count(b"\r\n"), "every line ends CRLF")
        text = data.decode("ascii")
        self.assertIn("tools\\setup_report.py --step", text)
        self.assertIn("setup_report.py --first-start", text)
        self.assertNotIn("a release bundles", text)

    @unittest.skipIf(os.name == "nt", "sh script")
    def test_failure_path_shows_first_error_log_and_writes_a_scrubbed_file(self):
        user = getpass.getuser()
        with tempfile.TemporaryDirectory(prefix="sa_start_") as tmp:
            tree = os.path.join(tmp, "src")
            os.makedirs(tree)
            os.makedirs(os.path.join(tree, "tools"))
            for name in ["start.sh", "VERSION"] + ["tools/" + f for f in os.listdir(os.path.join(REPO, "tools")) if f.endswith(".py")]:
                shutil.copy2(os.path.join(REPO, name), os.path.join(tree, name))
            shutil.copytree(os.path.join(REPO, "tools", "games"), os.path.join(tree, "tools", "games"))
            build = os.path.join(tmp, "build")
            os.makedirs(build)
            # the stub: writes a compiler failure into the launcher's build log and fails
            log = ERROR_LOG % {"home": os.path.expanduser("~")}
            stub = ("import os, sys\nopen(os.path.join(os.environ['SA_BUILD_DIR'], 'build_launcher.log'), 'w').write(%r)\n"
                    "print('[build] GTASALauncher failed'); sys.exit(7)\n" % log)
            with open(os.path.join(tree, "tools", "build.py"), "w") as f:
                f.write(stub)
            env = dict(os.environ, SA_BUILD_DIR=build, SA_HOME=os.path.join(tmp, "home"), PYTHONDONTWRITEBYTECODE="1")
            run = subprocess.run(["sh", "start.sh", "--no-launch"], cwd=tree, env=env, capture_output=True, text=True, timeout=300)
            out = run.stdout + run.stderr
            self.assertEqual(run.returncode, 7, out)
            self.assertIn("First start", out)  # said before it builds
            self.assertIn("setup stopped: building the launcher (exit code 7)", out)
            self.assertIn("undeclared identifier", out)  # the first error, not only the tail
            self.assertIn("build_launcher.log", out)  # where the full log is
            report = os.path.join(tree, "setup-report.txt")
            self.assertTrue(os.path.isfile(report), out)
            with open(report, encoding="utf-8") as f:
                body = f.read()
            self.assertIn("undeclared identifier", body)
            self.assertIn("exit code: 7", body)
            self.assertNotIn(os.path.expanduser("~"), body)
            if len(user) >= 3:
                self.assertNotIn(user, body)


if __name__ == "__main__":
    unittest.main()
