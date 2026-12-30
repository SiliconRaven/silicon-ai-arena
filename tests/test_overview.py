"""Verify the analysis index against its public inputs, including the ZIP file list."""
from fractions import Fraction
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
        self.assertFalse({"helium", "opus56"} & {p for _, p in overview.tasks("element").values()})

    def test_source_and_kit_changes(self):
        data = overview.load_records("mech", "revisions")
        edited = overview.by_task("mech", data)
        fixed = overview.by_task("mech", data, fixed_kit=True)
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
        checks = [args[-1].split(".")[1] for args in CHECKS if args[-1].startswith("analysis.")]
        self.assertCountEqual(checks, ["datasets", "outcomes", "practice", "faults", "tool_failures", "overview", "siege"])
        for check in checks:
            self.assertIn(f"scripts/{check}.py", ANALYSIS)
        linked = set(re.findall(r"\]\(([^)#]+\.md)(?:#[^)]*)?\)", report))
        reports = {f for f in ANALYSIS if f.endswith(".md") and f != "README.md"}
        self.assertFalse(reports - linked)

    def test_find_the_same_three_reports_for_every_game(self):
        games = ("chain", "element", "mech", "knockback", "escort", "dungeon", "smash")
        pages = ("PRACTICE.md", "FAULTS.md", "RESULTS.md")
        expected = {f"game/{g}/{p}" for g in games for p in pages}
        self.assertEqual({name for name in ANALYSIS if name.endswith(".md")},
                         expected | {"README.md", "METHODOLOGY.md", "DATA_SCHEMA.md",
                                     "game/siege/RESULTS.md"})  # Only this page so far
        for game in games:
            for page in pages:
                body = (overview.HERE / "game" / game / page).read_text(encoding="utf-8")
                links = set(re.findall(r"\]\(([^)#]+\.md)(?:#[^)]*)?\)", body))
                self.assertTrue(set(pages) - {page} <= links, f"{game}/{page}")
                self.assertIn("../../README.md", links)
                self.assertIn("../../DATA_SCHEMA.md", links)
                self.assertIn("](data/)", body)

    def test_table_explains_every_column_and_pairing_rules(self):
        report = (overview.HERE / "README.md").read_text(encoding="utf-8")
        after = report.split(overview.END, 1)[1]
        glossary, criteria = after.split("### 怎样的改版才能比较", 1)
        headings = [s.strip() for s in overview.table().splitlines()[0].strip("|").split("|")]
        self.assertEqual(re.findall(r"^\| ([^|]+?) \|", glossary, re.M)[1:], headings)
        for condition in ("随机种子", "出生", "程序指纹", "装备", "每版", "源文件"):
            self.assertIn(condition, criteria.split("\n## ", 1)[0])
