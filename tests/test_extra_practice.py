import unittest

from analysis import practice as unified
from analysis import extra_practice as ep


class ExtraPracticeTests(unittest.TestCase):
    def test_public_reconciliation(self):
        sections = ep.sections()
        for slug in ("chain", "element"):
            page = (unified.HERE / slug / "PRACTICE.md").read_text(encoding="utf8")
            self.assertIn(sections[unified.GAMES[slug]].strip(), page)
        text = "\n".join(sections.values())
        for token in ("47/8/28", "25/2/15", "27/2/17", "2/5/1", "7/0/4",
                      "10 对（100 组", "8 对（76 组", "318 组"):
            self.assertIn(token, text)

    def test_duplicate_or_nonadjacent_reference(self):
        seq = [[i, 0, 1, 1, [[i]]] for i in range(3)]
        ref = [0, 0, 1, 1, 2]
        with self.assertRaises(ValueError):
            ep.summarize([seq], [ref, ref])
        with self.assertRaises(ValueError):
            ep.summarize([seq], [[0, 0, 2, 1, 3]])

    def test_same_version_and_schedule_change(self):
        seq = [[1, 0, 1, 1, [[1]]], [1, 0, 2, 1, [[1]]], [2, 0, 3, 1, [[2]]]]
        result = ep.summarize([seq], ep.all_refs([seq]))
        self.assertEqual((result["same"], result["different"], result["S"]), (1, 1, 0))
