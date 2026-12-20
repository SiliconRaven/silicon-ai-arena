import copy
import unittest

from analysis import tool_failures as audit


class ToolFailureTests(unittest.TestCase):
    def setUp(self):
        self.rows = audit.read(audit.HERE / "data/tool_failures.json")
        self.expected, self.following = audit.index()

    def test_public_snapshot(self):
        audit.verify(self.rows, self.expected)
        self.assertEqual(len(self.rows), 178)
        self.assertIn(audit.render(self.rows, self.following),
                      (audit.HERE / "METHODOLOGY.md").read_text(encoding="utf-8"))
        for game in (*audit.GAMES, "dungeon", "smash"):
            page = (audit.HERE / game / "PRACTICE.md").read_text(encoding="utf-8")
            self.assertIn(audit.game_section(game), page)

    def test_missing_or_duplicate(self):
        for rows in (self.rows[:-1], self.rows + self.rows[:1]):
            with self.assertRaises(ValueError):
                audit.verify(rows, self.expected)

    def test_invalid_result_or_recovery(self):
        for changes in ({"counts": {"results": 1}}, {"later": [], "last": ["edit"]},
                        {"later": [], "zero": ["build"]}, {"private": 1}):
            rows = copy.deepcopy(self.rows)
            rows[0].update(changes)
            with self.assertRaises(ValueError):
                audit.verify(rows, self.expected)
