#!/usr/bin/env python3
"""Unit tests for the name table in tools/guestdb.py / tools/guestfn.py: the demangler, reading the two csv files, and a tree
without them (they are private). A temp tree, no game files.

    python3 -m unittest discover -s tests/tools -v       (or: python3 tests/tools/test_guest_names.py)
"""
import io
import os
import shutil
import sys
import tempfile
import unittest
from contextlib import redirect_stdout

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(REPO, "tools"))
import guestdb as db  # noqa: E402
import guestfn  # noqa: E402

FUNCS = """us_addr,name,pal_addr,match
0x00200000,Put__5CShedFP4CBox,0x00200000,exact
0x00200100,Put__5CShedFi,0x00200100,exact
0x00200200,Take__5CShedFv,0x00200200,near 0.93
bad line
"""
GLOBALS = """us_addr,name,pal_addr,votes
0x00700000,ms_count__5CShed,0x00700100,7
"""


class DemangleTest(unittest.TestCase):
    def test_names(self):
        for raw, want in {
            "Add__6CWorldFP7CEntity": "CWorld::Add",
            "Clone__9CTaskFallCFv": "CTaskFall::Clone",
            "__ct__7CVectorFfff": "CVector::CVector",
            "__dt__5CRGBAFv": "CRGBA::~CRGBA",
            "__vt__6CPlane": "CPlane::vtable",
            "__as__7CMatrixFRC7CMatrix": "CMatrix::operator=",
            "__nw__FUi": "operator new",
            "__ml__FRC7CMatrixRC7CVector": "operator*",
            "ms_pedsLoaded__10CStreaming": "CStreaming::ms_pedsLoaded",
            "FindPlayerSpeed__Fi": "FindPlayerSpeed",
            "Get__Q23Foo3BarFv": "Foo::Bar::Get",
            "__dt__15CSeek_LT_7CRadius_GT_Fv": "CSeek<CRadius>::~CSeek",
            "New__20CPool_LT_4CPed_CM_6CPed_2_GT_Fv": "CPool<CPed,CPed_2>::New",
            "Remove__13CLink_LT_P4CBox_GT_Fv": "CLink<CBox*>::Remove",
            "push__12CStack_LT_i_CM_16_GT_FRCi": "CStack<i,16>::push",
            "RwTextureCreate": "RwTextureCreate",
            "_rwFoo__bar": "_rwFoo__bar",
            "__main": "__main",
            "X__99CTooShort": "X__99CTooShort",
        }.items():
            self.assertEqual(db.demangle(raw), want)


class TableTest(unittest.TestCase):
    def setUp(self):
        self.root = tempfile.mkdtemp(prefix="guestnames_")
        self.addCleanup(shutil.rmtree, self.root, True)

    def write_tables(self):
        d = os.path.join(self.root, "internal", "research", "names")
        os.makedirs(d)
        for name, text in (("functions_us.csv", FUNCS), ("globals_us.csv", GLOBALS)):
            with open(os.path.join(d, name), "w") as f:
                f.write(text)

    def search(self, what):
        out = io.StringIO()
        with redirect_stdout(out):
            code = guestfn.by_name(what, self.root, False)
        return code, out.getvalue()

    def test_absent(self):
        self.assertEqual(db.name_table(self.root), [])
        self.assertEqual(self.search("CShed")[0], 1)

    def test_status(self):
        self.write_tables()
        got = {e["addr"]: (e["name"], e["status"]) for e in db.name_table(self.root)}
        self.assertEqual(got, {0x200000: ("CShed::Put", "name table (code match)"), 0x200100: ("CShed::Put", "name table (code match)"),
                               0x200200: ("CShed::Take", "name table (similarity 0.93)"),
                               0x700000: ("CShed::ms_count", "name table (7 votes)")})

    def test_search(self):
        self.write_tables()
        code, out = self.search("CShed::Put")
        self.assertEqual(code, 0)
        self.assertIn("0x00200000", out)
        self.assertIn("0x00200100", out)
        self.assertNotIn("!!", out)  # overloads are no clash
        self.assertIn("0x00700000", self.search("ms_cou")[1])
        self.assertIn("0x00200200", self.search("Take__5CShed")[1])
        self.assertIn("CShed::Take", "\n".join(guestfn.describe(0x200200, self.root)["lines"]))


if __name__ == "__main__":
    unittest.main()
