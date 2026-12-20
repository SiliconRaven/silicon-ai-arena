import unittest

from analysis import escort


class EscortAnalysisTest(unittest.TestCase):
    def setUp(self):
        self.data = escort.load()

    def test_public_report(self):
        escort.validate(self.data)
        self.assertEqual(escort.REPORT.read_text(encoding="utf-8"), escort.render(self.data))

    def test_missing_game(self):
        self.data["signals"].pop()
        with self.assertRaisesRegex(ValueError, "games"):
            escort.validate(self.data)

    def test_impossible_translation(self):
        self.data["signals"][0][1] = 16
        with self.assertRaisesRegex(ValueError, "signals"):
            escort.validate(self.data)

    def test_duplicate_missing_result(self):
        self.data["players"]["fable"]["practice"][6] += 1
        with self.assertRaisesRegex(ValueError, "practice totals"):
            escort.validate(self.data)

    def test_extra_change_in_pair(self):
        self.data["suites"]["43"][0][0] += 1
        with self.assertRaisesRegex(ValueError, "suite pairing"):
            escort.validate(self.data)

    def test_ledger_disagrees(self):
        self.data["teams"]["GPT"][0] += 1
        with self.assertRaisesRegex(ValueError, "GPT"):
            escort.validate(self.data)
