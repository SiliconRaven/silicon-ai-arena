import unittest

from analysis import early


class EarlyTests(unittest.TestCase):
    def test_published(self):
        data = early.load()
        games = {"机器人小队": "dungeon", "全明星大乱斗": "smash"}
        for report, sections in (("FAULTS.md", early.fault_sections()),
                                 ("PRACTICE.md", early.practice_sections())):
            self.assertEqual(set(sections), set(games))
            for name, body in sections.items():
                with self.subTest(game=name, report=report):
                    self.assertTrue(body.strip())
                    self.assertNotRegex(body, r"(?m)^#{1,2} ")
                    self.assertIn(body, (early.HERE / games[name] / report).read_text(encoding="utf8"))
        versions = [v for t in data["dungeon"].values() for v in t["versions"]]
        self.assertEqual(sum(bool(v.get("own_opponent")) for v in versions), 19)
        self.assertEqual(sum(v["online"] for v in versions if v.get("own_opponent") == 2), 31)
        self.assertEqual(sum(a != b for _, a, b in data["sol_pairs"]), 11)

    def test_wrong_version(self):
        data = early.load()
        data["dungeon"]["opus"]["final"] = 11
        with self.assertRaises(ValueError):
            early.validate(data)

    def test_bad_rank(self):
        data = early.load()
        data["dungeon"]["sol"]["batches"][0][2][0][1] = 0
        with self.assertRaises(ValueError):
            early.validate(data)

    def test_different_denominators(self):
        data = early.load()
        data["dungeon"]["astra"]["versions"][0]["online"] += 1
        with self.assertRaises(ValueError):
            early.validate(data)

    def test_missing_end(self):
        data = early.load()
        data["smash_end"].pop("sol-r2")
        with self.assertRaises(ValueError):
            early.validate(data)
