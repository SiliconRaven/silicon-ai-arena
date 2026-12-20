import copy
import unittest

from analysis import tool_failures as audit


class ToolFailureTests(unittest.TestCase):
    def setUp(self):
        self.rows = audit.load_rows()
        self.expected, self.following = audit.index()

    def test_public_snapshot(self):
        audit.verify(self.rows, self.expected)
        self.assertEqual(len(self.rows), 178)
        counts = audit.totals(self.rows)
        self.assertEqual((counts["result_count"], counts["unknown_count"], counts["negative_count"],
                          counts["excluded_negative_count"]), (19437, 2073, 418, 98))
        self.assertEqual([counts[k] for k in audit.KINDS], [30, 53, 4, 233])

    def test_rendered_pages(self):
        self.assertIn(audit.render(self.rows, self.following),
                      (audit.HERE / "METHODOLOGY.md").read_text(encoding="utf-8"))
        for game in (*audit.GAMES, "dungeon", "smash"):
            page = (audit.HERE / "game" / game / "PRACTICE.md").read_text(encoding="utf-8")
            self.assertIn(audit.game_section(game), page)

    def test_missing_or_duplicate(self):
        for rows in (self.rows[:-1], self.rows + self.rows[:1]):
            with self.assertRaises(ValueError):
                audit.verify(rows, self.expected)

    def test_invalid_result_or_recovery(self):
        for changes in ({"result_count": 1}, {"positive_after_candidate": []},
                        {"zero_exit_after_candidate": ["build"]}, {"private": 1},
                        {"positive_after_last_candidate": ["shell", "shell"]},
                        {"player_id": "unlisted"}, {"unknown_count": False}, {"event_counts": {}}):
            rows = copy.deepcopy(self.rows)
            rows[0].update(changes)
            with self.subTest(changes=changes), self.assertRaises(ValueError):
                audit.verify(rows, self.expected)
