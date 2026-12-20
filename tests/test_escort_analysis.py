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
                self.assertIn(body, (escort.HERE / "escort" / report).read_text(encoding="utf8"))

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
