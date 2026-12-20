"""Regression checks for the public replay summary and its privacy boundary."""
import unittest
from collections import Counter

from analysis import HERE, replay_faults as rf


class ReplayFaultTests(unittest.TestCase):
    def setUp(self):
        self.data = rf.load()

    def test_summary(self):
        sections = rf.fault_sections()
        self.assertEqual(set(sections), {"knockback", "mech", "smash"})
        for game, section in sections.items():
            report = HERE / "game" / game / "FAULTS.md"
            self.assertIn(section, report.read_text(encoding="utf-8"))
        self.assertEqual(sum(n for _, n in rf.STAGES.values()), 17088)
        totals = Counter()
        for stage in self.data.values():
            for seat in stage["players"].values():
                totals.update(seat)
        self.assertEqual((totals["fault_count"], totals["time_share_timeout_count"], totals["validation_timeout_count"]), (231, 482, 16))
        self.assertEqual(sum(s["affected_match_count"] for s in self.data.values()), 349)
        self.assertEqual(totals["affected_seat_count"], 686)
        self.assertEqual(sum(not c["affected_seat_count"] for c in self.data["mech/team1"]["players"].values()), 10)

    def test_record_keys_and_coverage(self):
        rows = rf.load_records("smash", "faults")
        self.assertEqual(len(rows), 12)
        for invalid in [rows + [rows[0]], rows + [rows[1]], rows[1:],
                        [dict(rows[0], stage_id="r1"), *rows[1:]],
                        [dict(rows[0], affected_match_count=True), *rows[1:]]]:
            with self.assertRaises(ValueError):
                rf.by_stage("smash", invalid)
        del rows[1]["validation_timeout_count"]
        with self.assertRaises(ValueError):
            rf.by_stage("smash", rows)

    def test_kimi(self):
        for stage, multi, share, validation in [("r1", 7, 18, 2), ("r2", 17, 6, 0)]:
            c = self.data["knockback/" + stage]["players"]["kimi"]
            self.assertEqual((c["fault_count"] - c["multi_seat_fault_count"], c["multi_seat_fault_count"]), (40, multi))
            self.assertEqual((c["time_share_timeout_count"], c["validation_timeout_count"]), (share, validation))

    def test_counts_must_match_each_public_seat(self):
        a = self.data["knockback/r1"]
        a["players"]["kimi"]["fault_count"] -= 1
        a["players"]["terra"]["fault_count"] += 1
        with self.assertRaises(ValueError):
            rf.check("knockback/r1", a)

    def test_same_turn_accounting(self):
        a = self.data["mech/solo"]
        a["multi_seat_turn_count"] += 1
        with self.assertRaises(ValueError):
            rf.check("mech/solo", a)

    def test_extra_fields_rejected(self):
        a = self.data["mech/team1"]
        a["players"]["kimi-team1"]["extra"] = 1
        with self.assertRaises(ValueError):
            rf.check("mech/team1", a)
