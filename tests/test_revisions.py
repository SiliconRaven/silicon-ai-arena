import unittest
from unittest.mock import patch

from analysis import practice as unified
from analysis import revisions


class RevisionTests(unittest.TestCase):
    def setUp(self):
        self.data = revisions.load()

    def test_snapshot(self):
        self.assertEqual((len(self.data["revisions"]), len(self.data["games"])), (98, 48))
        self.assertEqual((self.data["player_count"], self.data["practice_count"],
                          self.data["replay_count"]), (16, 147, 1417))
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
        self.assertIn(revisions.report(self.data).strip(), (unified.HERE / "game" / "chain/PRACTICE.md").read_text(encoding="utf8"))

    def test_place_can_differ_from_rank_points(self):
        counts = revisions.summarize({
            "games": [dict(score_units=1667, kills=1, place_direction=0, frequency=1)],
            "revisions": [dict(up=1, flat=0, down=0, score_units=1667, kills=1)],
        })
        self.assertEqual(counts["rank", 1, -1], 1)
        self.assertEqual(counts["place", 1, 0], 1)
        self.assertEqual(revisions.sign(-8, 8), 0)

    def test_missing_game_rejected(self):
        self.data["games"].pop()
        with self.assertRaises(ValueError):
            revisions.summarize(self.data)

    def test_historical_sample_must_be_exact(self):
        archive = revisions.archive("chain")
        archive[1]["chain_first"].pop()
        with patch.object(revisions, "archive", return_value=archive):
            with self.assertRaises(ValueError):
                revisions.load()
