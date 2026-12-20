"""Verify the analysis index against its public inputs, including the ZIP file list."""
from fractions import Fraction
import json
import re
import unittest

from analysis import overview
from analysis.__main__ import CHECKS
from selftest.export_selftest import ANALYSIS


class AnalysisIndexTests(unittest.TestCase):
    def test_weighting_can_reverse_direction(self):
        counts = overview.describe([[Fraction(2)] * 4, [], [Fraction(-3)]])
        self.assertEqual(counts, (2, 3, 5, "4 / 0 / 1", 1, "1 / 0 / 1", Fraction(-1, 2)))

    def test_one_task_per_set_of_launches(self):
        for game, expected in (("mech", 32), ("knockback", 20), ("chain", 57), ("element", 24)):
            self.assertEqual(len(overview.tasks(game)), expected)
        self.assertNotIn("helium", [p for _, p in overview.tasks("element").values()])

    def test_source_and_kit_changes(self):
        data = json.loads(overview.practice_legacy.DATA.read_bytes())
        edited = list(overview.legacy("mech", data))
        fixed = list(overview.legacy("mech", data, fixed_kit=True))
        self.assertEqual(overview.describe(edited)[:4], (25, 32, 100, "44 / 28 / 28"))
        self.assertEqual(overview.describe(fixed)[:4], (22, 32, 82, "33 / 26 / 23"))
        for full, subset in zip(edited, fixed, strict=True):
            self.assertLessEqual(len(subset), len(full))

    def test_public_report_and_packaging(self):
        report = (overview.HERE / "README.md").read_text(encoding="utf-8")
        self.assertIn(overview.table(), report)
        self.assertEqual(len(ANALYSIS), len(set(ANALYSIS)))
        for name in ANALYSIS:
            self.assertTrue((overview.HERE / name).is_file(), name)
        checks = [args[-1].split(".")[1] + ".py" for args in CHECKS if args[-1].startswith("analysis.")]
        self.assertCountEqual(checks, [f for f in ANALYSIS if f.endswith(".py") and not f.startswith("__")])
        linked = set(re.findall(r"\]\(([^)#]+\.md)(?:#[^)]*)?\)", report))
        reports = {f for f in ANALYSIS if f.endswith(".md") and f != "README.md"}
        self.assertFalse(reports - linked)
