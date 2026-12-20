import unittest

from analysis import chain_faults as cf


class ChainFaultTests(unittest.TestCase):
    def test_bins(self):
        stats = cf.read(cf.DATA)["ep1-h1"]
        cf.validate(stats, 58240, 295, 295)
        for key in ["turn_0", "ms_lt80", "games", "cpu_timeout", "replay_games"]:
            with self.subTest(key=key), self.assertRaises(ValueError):
                cf.validate(stats | {key: 999}, 58240, 295, 295)

    def test_weight_by_affected_seats(self):
        groups = [cf.Seats(5, 3, 1, 2), cf.Seats(11, 1, 0, 0), cf.Seats(1, 1, 1)]
        self.assertEqual(cf.matched(groups), (4, 1, 0.75))
        with self.assertRaises(ValueError):
            cf.Seats().add(2, False)

    def test_report(self):
        text = cf.render()
        self.assertIn("15/1,638", text)
        self.assertIn(text.strip(), (cf.HERE / "chain/FAULTS.md").read_text(encoding="utf-8"))
