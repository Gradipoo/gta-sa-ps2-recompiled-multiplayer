#!/usr/bin/env python3
"""tools/test_budget.py: what is one hidden run too many (no game)."""
import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools"))
import test_budget as tb  # noqa: E402


def run(branch="w-x", cmd="net_check.py", build="1-1", **more):
    return dict({"branch": branch, "cmd": cmd, "build": build, "start": 1000.0, "min": 5.0}, **more)


class Budget(unittest.TestCase):
    def why(self, *runs, name="w-x", cmd="net_check.py", build="1-1", now=1000.0):
        return tb.refusal(dict(enumerate(runs)), name, cmd, build, now)

    def test_repeats(self):
        self.assertIsNone(self.why())
        self.assertIsNone(self.why(run()))
        self.assertIn("2 times", self.why(run(), run()))
        self.assertIsNone(self.why(run(), run(), build="2-2"), "a new build may be checked again")
        self.assertIsNone(self.why(run(), run(), cmd="other.py"))
        self.assertIsNone(self.why(run("w-y"), run("w-y")), "another branch's runs do not count")

    def test_minutes(self):
        self.assertIn("test minutes", self.why(run(cmd="a", min=70.0), run(cmd="b", min=60.0)))
        self.assertIsNone(self.why(run("main", "a", min=700.0), name="main"))
        open_run = {k: v for k, v in run(cmd="a").items() if k != "min"}
        self.assertEqual(tb.minutes(open_run, 1000.0 + 600), 10)
        self.assertEqual(tb.minutes(open_run, 1000.0 + 90000), 30, "a killed run does not use up the day")

    def test_command(self):
        self.assertEqual(tb.command(["/x/net_check.py", "--port", "4711", "--part", "two", "--keep", "/tmp/a"]), "net_check.py --part two")


if __name__ == "__main__":
    unittest.main()
