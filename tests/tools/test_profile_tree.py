#!/usr/bin/env python3
"""tools/profile_tree.py: names, the class view's counting and its work without the private name table."""
import pathlib
import subprocess
import sys
import tempfile
import unittest

TOOLS = str(pathlib.Path(__file__).resolve().parents[2] / "tools")
sys.path.insert(0, TOOLS)
import profile_tree as pt  # noqa: E402


class ProfileTree(unittest.TestCase):
    def test_names(self):
        for name, plain in (("Process__5CGameFv", "CGame::Process"), ("__ct__4CPedFUi", "CPed::CPed"), ("__dt__4CPedFv", "CPed::~CPed"),
                            ("RenderScene__Fv", "RenderScene"), ("_rwFrameSyncDirty", "_rwFrameSyncDirty"), ("__nw__FUi", "__nw"),
                            ("Reset__Q27CCamera4CCamFv", "CCamera.CCam::Reset")):
            self.assertEqual(pt.demangled(name), plain)
        self.assertEqual(pt.class_of("CTaskSimpleFall::ProcessPed"), "CTask*")
        self.assertEqual(pt.class_of("CPed::ProcessControl"), "CPed")
        self.assertEqual(pt.class_of("memcpy"), "(free functions)")

    def test_classes_count_each_sample_once(self):
        stacks = [(3, ["CPed", "CTask*", "CPed", None]), (2, ["CPed", "CTask*"]), (5, [None])]
        within, owned, itself = pt.class_counts(stacks, lambda f: f)
        self.assertEqual(dict(within), {"CPed": 5, "CTask*": 5})
        self.assertEqual(dict(owned), {"CPed": 3, "CTask*": 2, "(no name on the stack)": 5})
        self.assertEqual(dict(itself), {"CTask*": 2})

    def test_tree(self):
        root = pt.call_tree([(3, ["a", "b", "c", "b"]), (1, ["b", "d"]), (9, ["a"])], lambda f: f == "b")
        self.assertEqual(root, [4, {"c": [3, {"b": [3, {}]}], "d": [1, {}]}])

    def test_runs_without_the_private_table(self):
        with tempfile.TemporaryDirectory() as folder:
            path = str(pathlib.Path(folder) / "stacks.txt")
            with open(path, "w", encoding="utf-8") as fh:
                fh.write("window 5 total 4\n3 0x00246610;0x00243370;memcpy\n1 0x00246610\n")
            for more in ([], ["--classes"], ["--tree", "0x246610", "--fps", "100"]):
                r = subprocess.run([sys.executable, "-c", "import sys; sys.path.insert(0, %r); import profile_tree as p; p.private_names = dict; "
                                    "sys.argv[1:] = %r; p.main()" % (TOOLS, [path] + more)], capture_output=True, text=True)
                self.assertEqual(r.returncode, 0, r.stderr)
                self.assertIn("4 samples", r.stdout)


if __name__ == "__main__":
    unittest.main()
