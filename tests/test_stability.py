import unittest
from pathlib import Path

from analysis.outcomes import GAMES, render
from analysis.stability import Board, sensitivity


class StabilityTests(unittest.TestCase):
    def test_published_tables(self):
        outputs = render()
        root = Path(__file__).resolve().parents[1] / "analysis"
        self.assertEqual(set(outputs), {f"game/{game}/{name}" for game in GAMES
                                        for name in ("data/sensitivity.json", "RESULTS.md")})
        for name, body in outputs.items():
            with self.subTest(name=name):
                self.assertEqual(body.encode("utf-8"), (root / name).read_bytes())
                if name.endswith(".md"):
                    for heading in ("正式赛跨轮比较", "地图与对手敏感性", "同组换位成绩", "复核方法"):
                        self.assertEqual(body.count(f"\n## {heading}\n"), 1)
        report = "\n".join(body for name, body in outputs.items() if name.endswith(".md"))
        self.assertEqual(report.count("换位不完整"), 35)
        self.assertIn("**3.44**", report)
        self.assertIn("**5.81**", report)
        self.assertIn("1/9 ·", report)
        self.assertIn("1/7 ·", report)
        self.assertEqual(report.count("不可估"), 3)

    def test_remove_champion_does_not_count_as_flip(self):
        scores = {"A": 3, "B": 2, "C": 1}
        board = Board("pairs", "brawl", scores, {2: (1, 1)})
        for pair in ("AB", "BC", "CA"):
            board.add(pair, 2, {p: (scores[p], 0, 0) for p in pair})
        self.assertEqual(sensitivity(board, board.check(), "opponent")[0], "0/2 · 0 · 0")
        self.assertEqual(list(board.rank(("opponent", "A"))), ["B", "C"])

    def test_tier_weights_and_missing_tier(self):
        board = Board("weighted", "brawl", {"A": 6, "B": 3}, {2: (1, 1), 4: (2, 1)})
        for field in ("x", "y"):
            board.add(field, 2, {"A": (0, 0, 0), "B": (9, 0, 0)})
        board.add("z", 4, {"A": (9, 0, 0), "B": (0, 0, 0)})
        self.assertEqual(board.check(), board.rank(("map", "x")))
        self.assertIsNone(board.rank(("map", "z")))
        self.assertIsNone(board.rank(("opponent", "A")))
        board.official["A"] = 5
        with self.assertRaises(ValueError):
            board.check()
