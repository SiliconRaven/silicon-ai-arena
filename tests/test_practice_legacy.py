import unittest

from analysis import practice_legacy as practice
from analysis.datasets import load_records


class PracticeLegacyTests(unittest.TestCase):
    def setUp(self):
        self.data = practice.load()

    def test_report_and_coverage(self):
        sections = practice.sections(self.data)
        for game, expected in (("mech", (179, 994)), ("knockback", (73, 299))):
            body = sections[practice.GAMES[game]]
            report = (practice.HERE / "game" / game / "PRACTICE.md").read_text(encoding="utf8")
            self.assertIn(body[body.index("## 练习覆盖与改版结果"):body.index("### 数据复核")], report)
            rows = self.data[game]["rows"]
            self.assertEqual(len(rows), len({(r["stage"], r["player"]) for r in rows}))
            changes = [v for r in rows for v in r["changes"] if v["n"]]
            self.assertEqual((len(changes), sum(v["n"] for v in changes)), expected)

    def test_unmatched_and_tied_are_distinct(self):
        for game in practice.GAMES:
            revisions = load_records(game, "revisions")
            missing = next(r for r in revisions if not r["matched_games"])
            tied = next(r for r in revisions if r["direction"] == "flat")
            self.assertEqual(tied["score_delta_mean"], 0)
            for key in ("score_delta_sum", "score_delta_mean", "direction",
                        "clean_score_delta_sum", "clean_score_delta_mean"):
                self.assertIsNone(missing[key])
                with self.assertRaises(ValueError):
                    practice.decode_delta({**missing, key: 0})

    def test_revision_keys(self):
        tasks = load_records("mech", "practice")
        revisions = load_records("mech", "revisions")
        for field in ("run_id", "task_id", "stage", "player_id", "revision_index"):
            with self.subTest(field=field), self.assertRaises(ValueError):
                practice.decode("mech", tasks, [{**revisions[0], field: None}, *revisions[1:]])

    def test_decode_uses_explicit_keys(self):
        for game in practice.GAMES:
            rows = load_records(game, "practice")
            changes = load_records(game, "revisions")
            self.assertEqual(self.data[game], practice.decode(game, rows[::-1], changes[::-1]))
            with self.assertRaises(ValueError):
                practice.decode(game, rows + rows, changes)

    def test_detect_pair_change(self):
        self.data["mech"]["rows"][0]["changes"][0]["points"] += 1
        with self.assertRaises(ValueError):
            practice.validate(self.data)

    def test_detect_repeated_game(self):
        self.data["knockback"]["rows"][0]["counts"]["games"] += 1
        with self.assertRaises(ValueError):
            practice.validate(self.data)
