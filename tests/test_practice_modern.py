import unittest

from analysis import practice as unified
from analysis import practice_modern as pm


class PracticeModernTests(unittest.TestCase):
    def test_public_archive(self):
        sections = pm.sections()
        for slug in ("chain", "element"):
            page = (unified.HERE / slug / "PRACTICE.md").read_text(encoding="utf8")
            self.assertIn(sections[unified.GAMES[slug]].strip(), page)
        report = "\n".join(sections.values())
        for expected in ("811/174 | 637/599", "1220/673 | 547/542",
                         "121/11/81 | 31/7/24", "101/21/67 | 0/0/0",
                         "60/3/35，逐局升/平/降 375/270/293",
                         "119/14/80", "59/5/34", "4/1/0，逐局升/平/降 14/16/6"):
            self.assertIn(expected, report)

    def test_filter_and_precision(self):
        def run(v, batch, score, strong=1):
            return [v, 0, batch, strong, [[score, 1, [0], 0, 0]]]

        rows = [run(1, 1, 0), [2, 2, 0, 0, []], run(2, 1, 1),
                run(2, 1, 1), run(3, 2, 3, 0), run(4, 2, 2, 0)]
        c = pm.measure(rows, [1, 0], "chain")
        self.assertEqual((c["edges"], c["same"], c["changed"]), (4, 1, 1))
        self.assertEqual((c["S+"], c["W-"], c["raw"]), (1, 1, 7))
        self.assertIn("0/1/0", pm.effect(c))

    def test_mismatched_game_counts(self):
        with self.assertRaises(ValueError):
            pm.compare({}, [[1]], [[2], [3]], "S")
