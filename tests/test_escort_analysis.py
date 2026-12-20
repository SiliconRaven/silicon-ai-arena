import unittest

from analysis import escort


class EscortAnalysisTest(unittest.TestCase):
    def setUp(self):
        self.data = escort.load()

    def test_public_report(self):
        escort.validate(self.data)
        for report, body in (("FAULTS.md", escort.fault_section()),
                             ("PRACTICE.md", escort.practice_section())):
            with self.subTest(report=report):
                self.assertTrue(body.strip())
                self.assertNotRegex(body, r"(?m)^#{1,2} ")
                self.assertIn(body, (escort.HERE / "game" / "escort" / report).read_text(encoding="utf8"))

    def test_missing_game(self):
        self.data["match_signal"].pop("M02")
        with self.assertRaisesRegex(ValueError, "games"):
            escort.validate(self.data)

    def test_impossible_translation(self):
        self.data["match_signal"]["M01"]["state_3_alerts"] = 16
        with self.assertRaisesRegex(ValueError, "signals"):
            escort.validate(self.data)

    def test_duplicate_missing_result(self):
        self.data["practice_summary"]["fable"]["missing_result"] += 1
        with self.assertRaisesRegex(ValueError, "practice totals"):
            escort.validate(self.data)

    def test_integer_practice_id(self):
        self.data["suite"][22]["practice_id"] = 22.0
        with self.assertRaisesRegex(ValueError, "suite IDs"):
            escort.validate(self.data)

    def test_extra_change_in_pair(self):
        self.data["suite"][43]["lineup"][0]["version"] += 1
        with self.assertRaisesRegex(ValueError, "suite pairing"):
            escort.validate(self.data)

    def test_ledger_disagrees(self):
        self.data["team_totals"]["GPT"]["points"] += 1
        with self.assertRaisesRegex(ValueError, "GPT"):
            escort.validate(self.data)

    def test_wrong_match_id(self):
        self.data["match_signal"]["M02"]["match_id"] = "M01"
        with self.assertRaisesRegex(ValueError, "identity"):
            escort.validate(self.data)

    def test_wrong_task(self):
        self.data["practice_summary"]["qwen"]["task_id"] = "other"
        with self.assertRaisesRegex(ValueError, "identity"):
            escort.validate(self.data)

    def test_wrong_sample_index(self):
        run = next(iter(self.data["run_snapshots"].values()))
        run["samples"][0]["sample_index"] = 2
        with self.assertRaisesRegex(ValueError, "versions"):
            escort.validate(self.data)

    def test_bad_match_count(self):
        self.data["practice_summary"]["astra"]["match_count"] += 1
        with self.assertRaisesRegex(ValueError, "practice"):
            escort.validate(self.data)

    def test_unknown_field(self):
        self.data["practice_summary"]["astra"]["extra"] = 1
        with self.assertRaisesRegex(ValueError, "schema"):
            escort.validate(self.data)

    def test_wrong_seat(self):
        self.data["player_totals"]["qwen"]["seat"] = 0
        with self.assertRaisesRegex(ValueError, "identity"):
            escort.validate(self.data)

    def test_duplicate_record(self):
        from unittest.mock import patch

        def duplicate(game, dataset):
            rows = original(game, dataset)
            return rows + rows[:1]

        original = escort.load_records
        with patch.object(escort, "load_records", duplicate):
            with self.assertRaisesRegex(ValueError, "duplicate"):
                escort.load()
