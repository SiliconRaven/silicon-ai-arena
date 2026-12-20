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
                    dataset = "faults" if report == "FAULTS.md" and games[name] == "dungeon" else "practice"
                    self.assertIn(f"(data/{dataset}.json)", body)
        versions = [v for t in data["dungeon"].values() for v in t["versions"]]
        self.assertEqual(sum(bool(v.get("opponent_role")) for v in versions), 19)
        self.assertEqual(sum(v["service_appearances"] for v in versions if v.get("opponent_role") == "opponent_only"), 31)
        self.assertEqual(sum(p["v9_first_winner_version"] != p["v9_second_winner_version"]
                             for p in data["sol_pairs"]), 11)

    def test_wrong_version(self):
        data = early.load()
        data["dungeon"]["opus"]["final_version"] = 11
        with self.assertRaises(ValueError):
            early.validate(data)

    def test_bad_rank(self):
        data = early.load()
        data["dungeon"]["sol"]["batches"][0]["results"][0]["rank"] = 0
        with self.assertRaises(ValueError):
            early.validate(data)

    def test_different_denominators(self):
        data = early.load()
        data["dungeon"]["astra"]["versions"][0]["service_appearances"] += 1
        with self.assertRaises(ValueError):
            early.validate(data)

    def test_missing_end(self):
        data = early.load()
        data["smash_end"].pop("sol-r2")
        with self.assertRaises(ValueError):
            early.validate(data)

    def test_rerun_seats(self):
        data = early.load()
        flags = [early.rerun_flags(row) for row in data["rerun"]]
        self.assertEqual(sum(changed for changed, _ in flags), 7)
        self.assertEqual(sum(changed and fault for changed, fault in flags), 3)
        data["rerun"][0]["seats"][0]["rerun_rank"] = 0
        with self.assertRaises(ValueError):
            early.validate(data)

    def test_timing(self):
        data = early.load()
        data["timing"]["kimi"]["over_budget_step_count"] = 1
        with self.assertRaises(ValueError):
            early.validate(data)
