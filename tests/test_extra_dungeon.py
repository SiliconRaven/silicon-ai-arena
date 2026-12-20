import unittest

from analysis import practice as unified
from analysis import extra_dungeon as extra


class ExtraDungeonTests(unittest.TestCase):
    def test_published(self):
        data = extra.load()
        self.assertIn(extra.render(data).strip(), (unified.HERE / "dungeon/PRACTICE.md").read_text(encoding="utf8"))
        self.assertEqual(sum(len(t["versions"]) for t in data["runs"]), 234)
        failures = [t for t in data["runs"] if t["end"] == "harness_failed"]
        self.assertCountEqual([(t["final"], t["baseline"]) for t in failures],
                              [(0, False), (0, True), (13, False)])

    def test_overlap(self):
        data = extra.load()
        data["overlap"]["minimax"] = 20
        with self.assertRaises(ValueError):
            extra.validate(data)

    def test_practice(self):
        data = extra.load()
        data["runs"][0]["versions"][0][6] += 1000
        with self.assertRaises(ValueError):
            extra.validate(data)

    def test_seal(self):
        data = extra.load()
        data["runs"][0]["final"] = 0
        with self.assertRaises(ValueError):
            extra.validate(data)
