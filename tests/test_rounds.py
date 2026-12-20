import unittest

from analysis import rounds


class RoundTests(unittest.TestCase):
    def test_digest(self):
        a = {"submission_sha256": "a"}
        self.assertEqual(rounds.digest(a, a), "同")
        self.assertEqual(rounds.digest(a, {"submission_sha256": "b"}), "异")
        self.assertEqual(rounds.digest(a, {}), "缺")
        self.assertEqual(rounds.digest(a, a | {"hash_scope": "other"}), "范围不同")

    def test_pairs(self):
        sizes = []
        for game, _, _, _, pair in rounds.groups():
            a, b = [rounds.join(game, *part) for part in pair]
            self.assertEqual(set(a), set(b))
            sizes.append(len(a))
            if game == "mech":
                self.assertEqual(a["grok", "hydrogen"][0]["rank"], 7)
                self.assertEqual(b["grok", "hydrogen"][0]["rank"], 1)
        self.assertEqual(sizes, [16, 10, 12, 8, 10, 12])

    def test_report(self):
        reports = rounds.sections()
        text = "\n".join(reports.values())
        self.assertIn("| 7 | 1 | +6 | 异 / 同 |", text)
        self.assertIn("minimax |", text)
        self.assertEqual(text.count("| 选手或固定队 |"), 6)
        self.assertEqual(len(reports), 7)
