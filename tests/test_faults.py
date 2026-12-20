"""Regression cases for public match incident counts."""
import unittest

from analysis.faults import Metric, paired_lines, reused, reports


class FaultTests(unittest.TestCase):
    def test_multiple_events_and_seats_in_one_game(self):
        metric = Metric()
        metric.add("a", ["A", "B", "C"], [3, 1, 0])
        metric.add("b", ["A", "B", "C"], [0, 0, 0])
        self.assertEqual((metric.games, metric.hit), (2, 1))
        self.assertEqual(metric.events.total(), 4)
        self.assertEqual(metric.affected.total(), 2)
        self.assertEqual(metric.exposure.total(), 6)
        self.assertIn("| 1 | A 3 次", metric.line("sample", {"A"}))

    def test_missing_or_invalid_counts(self):
        for values in ([0], [1, -1], [True, 1], [0, None]):
            with self.subTest(values=values), self.assertRaises(ValueError):
                Metric().add("a", ["A", "B"], values)

    def test_same_id_with_replacement_is_new_match(self):
        cache = {}
        row = {"id": "m1", "seats": [0, 1], "faults": [0, 0]}
        original = ["A", "B"]
        self.assertFalse(reused("extra10-h2", row, original, cache))
        self.assertTrue(reused("extra12-h2", row, original, cache))
        self.assertFalse(reused("extra12-h2", row, ["A", "B2"], cache))
        self.assertFalse(reused("extra12-h1", row, original, cache))
        with self.assertRaises(ValueError):
            reused("extra12-h2", dict(row, faults=[1, 0]), original, cache)

    def test_game_reports(self):
        rendered = reports()
        self.assertEqual({p.parent.name for p in rendered},
                         {"chain", "element", "mech", "knockback", "escort", "dungeon", "smash"})
        for path, text in rendered.items():
            with self.subTest(path=path):
                self.assertEqual(path.name, "FAULTS.md")
                self.assertEqual(text, path.read_text(encoding="utf-8"))
                self.assertIn("[赛程与成绩](RESULTS.md)", text)
                self.assertIn(f"[正式比分](../../../results/{path.parent.name}.md)", text)
                self.assertNotIn("(../../CASES.md)", text)

    def test_overlap_and_previous_attempts(self):
        report = "\n".join(paired_lines("knockback"))
        self.assertIn("2 席，至少一项为正的有 96 席、66 局", report)
        self.assertIn("其中 149 局最终所有席位 F 和 E 都是零", report)
        self.assertIn("其中 3 局最终所有席位 F 和 E 都是零", report)


if __name__ == "__main__":
    unittest.main()
