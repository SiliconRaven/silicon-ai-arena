"""Regression checks for the public replay summary and its privacy boundary."""
import unittest
from collections import Counter

from analysis import replay_faults as rf


class ReplayFaultTests(unittest.TestCase):
    def setUp(self):
        self.data = rf.read(rf.DATA)

    def test_summary(self):
        sections = rf.fault_sections()
        self.assertEqual(set(sections), {"knockback", "mech", "smash"})
        for game, section in sections.items():
            report = rf.HERE / game / "FAULTS.md"
            self.assertIn(section, report.read_text(encoding="utf-8"))
        self.assertEqual(sum(n for _, n in rf.STAGES.values()), 17088)
        totals = Counter()
        for stage in self.data.values():
            for seat in stage["players"].values():
                totals.update(seat)
        self.assertEqual((totals["f"], totals["share"], totals["validation"]), (231, 482, 16))
        self.assertEqual(sum(s["hit"] for s in self.data.values()), 349)
        self.assertEqual(totals["hit"], 686)
        self.assertEqual(sum(not c["hit"] for c in self.data["mech/team1"]["players"].values()), 10)

    def test_kimi(self):
        for stage, multi, share, validation in [("r1", 7, 18, 2), ("r2", 17, 6, 0)]:
            c = self.data["knockback/" + stage]["players"]["kimi"]
            self.assertEqual((c["f"] - c["multi_f"], c["multi_f"]), (40, multi))
            self.assertEqual((c["share"], c["validation"]), (share, validation))

    def test_counts_must_match_each_public_seat(self):
        a = self.data["knockback/r1"]
        a["players"]["kimi"]["f"] -= 1
        a["players"]["terra"]["f"] += 1
        with self.assertRaises(ValueError):
            rf.check("knockback/r1", a)

    def test_same_turn_accounting(self):
        a = self.data["mech/solo"]
        a["multi_turns"] += 1
        with self.assertRaises(ValueError):
            rf.check("mech/solo", a)

    def test_extra_fields_rejected(self):
        a = self.data["mech/team1"]
        a["players"]["kimi-team1"]["extra"] = 1
        with self.assertRaises(ValueError):
            rf.check("mech/team1", a)
