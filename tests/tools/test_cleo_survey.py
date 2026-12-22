#!/usr/bin/env python3
"""tools/cleo_survey.py: no verdict on a mod when its own input is incomplete, and a verdict that follows the game's rules."""
import os
import subprocess
import sys
import tempfile
import unittest

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TOOLS = os.path.join(REPO, "tools")


class CleoSurveyTest(unittest.TestCase):
    def run_tool(self, *args):
        env = dict(os.environ, SA_ELF=os.path.join(tempfile.gettempdir(), "no_such_elf"))
        return subprocess.run([sys.executable, os.path.join(TOOLS, "cleo_survey.py")] + list(args) + [os.path.join(REPO, "tests", "cleo")],
                              capture_output=True, text=True, env=env)

    def test_without_the_arity_table_it_says_incomplete_and_prints_no_verdict(self):
        r = self.run_tool()
        self.assertEqual(r.returncode, 3, r.stdout + r.stderr)
        self.assertIn("INCOMPLETE", r.stdout)
        self.assertNotIn("would run completely", r.stdout)
        self.assertNotIn("RUNS", r.stdout)

    def test_the_hand_table_only_mode_is_marked_and_has_no_totals(self):
        r = self.run_tool("--hand-table-only", "--quiet")
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("INCOMPLETE", r.stdout)
        self.assertNotIn("would run completely", r.stdout)
        for line in r.stdout.splitlines():
            if ": RUNS" in line or ": STOPS" in line:
                self.assertIn("INCOMPLETE", line)

    def verdict(self, *lines):
        """the survey's verdict on a small script (the operand table here: only what these scripts use)"""
        with tempfile.TemporaryDirectory() as d:
            src, arity = os.path.join(d, "s.txt"), os.path.join(d, "arity.txt")
            with open(src, "w") as f:
                f.write("\n".join(lines) + "\n0A93\n")
            with open(arity, "w") as f:
                f.write("0001 n\n0004 Nn\n")
            subprocess.run([sys.executable, os.path.join(TOOLS, "cleo_asm.py"), src, os.path.join(d, "s.cs")], check=True, capture_output=True)
            r = subprocess.run([sys.executable, os.path.join(TOOLS, "cleo_survey.py"), "--quiet", "--arity", arity, d], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            return r.stdout

    def test_a_write_to_a_global_runs_and_is_named(self):
        out = self.verdict("0004 $16 1")
        self.assertIn("RUNS", out)
        self.assertIn("[16]", out)

    def test_pc_memory_is_judged_by_the_memory_table(self):
        self.assertIn("RUNS", self.verdict("0A8C 0x96916E 1 1 0"))
        self.assertIn("RUNS", self.verdict("0A8C 0x96916E 1 @3 0"))
        self.assertIn("STOPS (PC memory", self.verdict("0A8C 0x96916E 1 2 0"))
        self.assertIn("STOPS (PC memory", self.verdict("0A8C 0x96916F 1 1 0"))
        self.assertIn("RUNS", self.verdict("0A8C 0xC81320 2 1 0"))
        self.assertIn("outside", self.verdict("0A8C 0xC81320 2 30 0"))
        self.assertIn("read-only", self.verdict("0A8C 0xC81318 2 1 0"))
        self.assertIn("RUNS", self.verdict("0A8D 0xC81320 2 0 @1"))
        self.assertIn("only known when it runs", self.verdict("0A8D @2 4 0 @1"))

    def test_a_marker_and_a_timer_are_in_the_table(self):
        self.assertIn("RUNS", self.verdict("03BC 1.0 2.0 3.0 4.0 @1", "014E $400 1", "014F $400", "03BD @1"))
        self.assertIn("STOPS", self.verdict("014E @4 1"))


if __name__ == "__main__":
    unittest.main()
