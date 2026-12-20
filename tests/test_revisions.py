import json
import unittest

from analysis import practice as unified
from analysis import revisions


class RevisionTests(unittest.TestCase):
    def setUp(self):
        self.data = json.loads((revisions.HERE / "data" / "revisions.json").read_text(encoding="utf-8"))

    def test_snapshot(self):
        counts = revisions.summarize(self.data)
        for key, expected in (
            ("revision", [60, 3, 35]),
            ("mixed", [56, 3, 35]),
            ("game", [375, 270, 293]),
            ("robust", [59, 5, 34]),
            ("opposite", [4, 0, 3]),
        ):
            self.assertEqual([counts[key, i] for i in (1, 0, -1)], expected)
        self.assertEqual(counts["place", 1, -1], 6)
        self.assertEqual(counts["place", -1, 1], 4)
        self.assertIn(revisions.report(self.data).strip(), (unified.HERE / "chain/PRACTICE.md").read_text(encoding="utf8"))

    def test_place_can_differ_from_rank_points(self):
        counts = revisions.summarize({
            "games": [[1667, 1, 0, 1]],
            "revisions": [[1, 0, 0, 1667, 1]],
        })
        self.assertEqual(counts["rank", 1, -1], 1)
        self.assertEqual(counts["place", 1, 0], 1)
        self.assertEqual(revisions.sign(-8, 8), 0)

    def test_missing_game_rejected(self):
        self.data["games"].pop()
        with self.assertRaises(ValueError):
            revisions.summarize(self.data)
