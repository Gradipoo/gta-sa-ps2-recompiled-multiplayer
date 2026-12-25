"""tools/source_times.py (only what an update changed is compiled) and tools/recompile.py's stamp (no new conversion without need)."""
import json, os, pathlib, shutil, sys, tempfile, time, unittest  # noqa: E401
from unittest import mock

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2] / "tools"))
import doctor, pack_content, recomplauncher, recompile, sa_paths, source_times as st, toolchain as tc  # noqa: E401,E402

DAY = 86400


def put(root, rel, text, when=None):
    path = os.path.join(root, *rel.split("/"))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        f.write(text)
    if when:
        os.utime(path, (when, when))
    return path


class SourceTimes(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="sa_times_")
        self.addCleanup(shutil.rmtree, self.dir, True)
        self.root, self.build = os.path.join(self.dir, "app"), os.path.join(self.dir, "build")
        patch = mock.patch.dict(os.environ)
        patch.start()
        self.addCleanup(patch.stop)
        os.environ.pop("SA_SYNC_INCREMENTAL", None)

    def unpack(self, texts, when):
        shutil.rmtree(self.root, ignore_errors=True)
        for rel, text in texts.items():
            put(self.root, rel, text, when)

    def settle(self):
        return st.date_files(self.root, self.build, log=lambda *a: None)

    def newer(self):
        """The files Ninja would compile: newer than the finished build (its log)."""
        done = os.path.getmtime(os.path.join(self.build, "release", ".ninja_log"))
        return sorted(os.path.relpath(os.path.join(d, n), self.root).replace(os.sep, "/") for d, _, names in os.walk(self.root)
                      for n in names if n not in ("VERSION", ".sa-source-stamp") and os.path.getmtime(os.path.join(d, n)) > done)

    def built(self, when):
        put(self.build, "release/.ninja_log", "x", when)

    OLD = {"CMakeLists.txt": "c", "src/a.cpp": "a", "src/b.cpp": "b", "src/h.h": "h"}
    NEW = dict(OLD, **{"src/b.cpp": "b2", "src/new.cpp": "n"})

    def test_an_update_dates_only_what_changed(self):
        now = time.time()
        for name, when in (("2020, as RecompLauncher's archive", 1577836800), ("later than the build", now - DAY // 4), ("before the build", now - 3 * DAY)):
            with self.subTest(name):
                shutil.rmtree(self.build, ignore_errors=True)
                self.unpack(self.OLD, now - 2 * DAY)
                self.settle()
                self.built(now - DAY)
                self.unpack(self.NEW, when)
                self.assertEqual(self.settle(), (3, 2))
                self.assertEqual(self.newer(), ["src/b.cpp", "src/new.cpp"])
                self.assertEqual(self.settle(), (0, 0))

    def test_a_build_of_unknown_source_is_made_again(self):
        self.unpack(self.OLD, 1577836800)
        self.built(time.time() - DAY)
        self.settle()
        self.assertEqual(len(self.newer()), len(self.OLD))

    def finished(self, inputs=None, log="1\t2\t3\ta.o\tx\n"):
        shutil.rmtree(self.build, ignore_errors=True)
        put(self.build, "release/.ninja_log", log, time.time() - DAY)
        put(self.build, "build_info.json", json.dumps({"inputs_hash": inputs or tc.game_inputs_hash(self.root, cache=False)}), time.time() - DAY)

    def dates(self):
        return {rel: os.path.getmtime(os.path.join(self.root, *rel.split("/"))) for rel in self.OLD}

    def test_the_launchers_update_finds_the_old_source_next_to_it(self):
        self.unpack(dict(self.OLD, VERSION="1"), time.time() - 2 * DAY)
        self.finished()
        before = self.dates()
        shutil.copytree(self.root, self.root + ".prev")
        self.unpack(dict(self.NEW, VERSION="2"), time.time() - DAY // 4)
        self.settle()
        self.assertEqual(self.newer(), ["src/b.cpp", "src/new.cpp"])
        self.assertEqual({k: v for k, v in self.dates().items() if k != "src/b.cpp"}, {k: v for k, v in before.items() if k != "src/b.cpp"})

    def test_the_bundle_copies_over_the_old_source(self):
        self.unpack(dict(self.OLD, VERSION="1"), time.time() - 2 * DAY)
        self.finished()
        new = os.path.join(self.dir, "bundle")
        for rel, text in dict(self.NEW, VERSION="2").items():
            put(new, rel, text, time.time() - 3 * DAY)  # older than the build, as a bundle's files can be
        with mock.patch.dict(sa_paths.PATHS, {"build": self.build}):
            sa_paths.sync_source(new, self.root, log=lambda *a: None)
        self.settle()
        self.assertEqual(self.newer(), ["src/b.cpp", "src/new.cpp"])

    def test_the_bundle_leaves_no_file_an_older_version_had(self):
        """0.4's src/game/sa_mod_install.cpp stayed in the source folder and stopped 0.5.0's build."""
        new = os.path.join(self.dir, "bundle")
        for rel, text in dict(self.NEW, VERSION="2").items():
            put(new, rel, text)
        self.unpack(dict(self.OLD, VERSION="1", **{"src/game/gone.cpp": "gone", "tools/gone.py": "gone"}), time.time() - DAY)
        kept = {"deps/manifest.json": "{}", "third_party/parallel-gs/mine.cpp": "mine", "sa.ini": "settings"}
        for rel, text in kept.items():
            put(self.root, rel, text)
        with mock.patch.dict(sa_paths.PATHS, {"build": self.build}):
            sa_paths.sync_source(new, self.root, log=lambda *a: None)
        self.assertEqual(set(st.build_files(self.root)) - {"third_party/parallel-gs/mine.cpp"}, set(st.build_files(new)))
        for rel in kept:
            self.assertTrue(os.path.isfile(os.path.join(self.root, *rel.split("/"))), rel)
        for rel in ("src/game/gone.cpp", "tools/gone.py"):  # set aside, not deleted
            self.assertTrue(os.path.isfile(os.path.join(self.root + "-dropped", *rel.split("/"))), rel)

    def test_an_old_build_that_is_not_certain_is_made_again(self):
        for what, inputs, log in (("another source", "0", "x"), ("an object was compiled twice", None, "1\t2\t3\ta.o\tx\n1\t2\t3\ta.o\ty\n")):
            with self.subTest(what):
                self.unpack(dict(self.OLD, VERSION="1"), time.time() - 2 * DAY)
                self.finished(inputs, log)
                shutil.rmtree(self.root + ".prev", ignore_errors=True)
                shutil.copytree(self.root, self.root + ".prev")
                self.settle()
                self.assertEqual(len(self.newer()), len(self.OLD))

    def test_recomplaunchers_files_all_have_one_date(self):
        sums = os.path.join(self.dir, "released.txt")
        for same in (True, False):  # the finished game is that release's, or another one's
            self.unpack(self.OLD, 1577836800)
            with mock.patch.object(st, "RELEASED", sums), mock.patch("builtins.print"), mock.patch.object(st, "FEWEST", 1):
                if same:
                    st.record("0.1.1", self.root)
                self.finished(None if same else "0")
                self.unpack(self.NEW, 1577836800)
                self.settle()
                self.assertEqual(self.newer(), ["src/b.cpp", "src/new.cpp"] if same else sorted(self.NEW))

    def test_not_in_a_clone_and_not_in_the_appimage(self):
        self.unpack(self.OLD, 1577836800)
        self.built(time.time() - DAY)
        with mock.patch.dict(os.environ, {"SA_SYNC_INCREMENTAL": "1"}):
            self.assertIsNone(self.settle())
        put(self.root, ".git", "gitdir: x")
        self.assertIsNone(self.settle())


class Stamp(unittest.TestCase):
    def setUp(self):
        self.root = tempfile.mkdtemp(prefix="sa_stamp_")
        self.addCleanup(shutil.rmtree, self.root, True)
        put(self.root, "ee/register_functions.cpp", "x")
        put(self.root, "vu1/vu1_compiled.cpp", "x")
        recompile.write_stamp("sa", self.root)

    def test_current_whatever_the_dates(self):
        self.assertIsNone(recompile.why_recompile("sa", self.root))
        put(self.root, "ee/register_functions.cpp", "x", 1577836800)
        self.assertIsNone(recompile.why_recompile("sa", self.root))

    def test_other_files_than_the_stamps(self):
        put(self.root, "ee/more.cpp", "x")
        self.assertIn("not the one its stamp", recompile.why_recompile("sa", self.root))

    def test_a_fix_asks_for_one_new_conversion(self):
        with mock.patch.object(pack_content, "REVISION", pack_content.REVISION + 1):
            self.assertIn("has a fix", recompile.why_recompile("sa", self.root))
            recompile.write_stamp("sa", self.root)
            self.assertIsNone(recompile.why_recompile("sa", self.root))

    def test_recomplauncher_knows_a_build_without_the_fix(self):
        put(self.root, "build_info.json", json.dumps({"generated_revision": pack_content.REVISION}))
        self.assertFalse(recomplauncher.fix_missing(self.root))
        with mock.patch.object(pack_content, "REVISION", pack_content.REVISION + 1):
            self.assertTrue(recomplauncher.fix_missing(self.root))
        self.assertFalse(recomplauncher.fix_missing(os.path.join(self.root, "nothing")))

    def test_the_doctor_says_both_numbers(self):
        with mock.patch.object(pack_content, "REVISION", 7):
            build = doctor.check_build()
        self.assertEqual(build["revision_wanted"], 7)
        self.assertLess(build["revision"], 7)


if __name__ == "__main__":
    unittest.main()
