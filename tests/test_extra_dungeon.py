import unittest

from analysis import extra_dungeon as extra


class ExtraDungeonTests(unittest.TestCase):
    def test_published(self):
        data = extra.load()
        self.assertIn("(data/archive.json)", extra.render(data))
        self.assertEqual(sum(len(t["versions"]) for t in data["runs"]), 234)
        failures = [t for t in data["runs"] if t["end_reason"] == "harness_failed"]
        self.assertCountEqual([(t["final_version"], t["baseline_only"]) for t in failures],
                              [(None, False), (None, True), (13, False)])

    def test_missing_submission_requires_null(self):
        data = extra.load()
        empty = next(t for t in data["runs"] if not t["versions"])
        empty["final_version"] = 0
        with self.assertRaises(ValueError):
            extra.validate(data)

    def test_overlap(self):
        data = extra.load()
        data["overlap"]["versions_matched"] = 20
        with self.assertRaises(ValueError):
            extra.validate(data)

    def test_practice(self):
        data = extra.load()
        data["runs"][0]["versions"][0]["last_places"] += 1000
        with self.assertRaises(ValueError):
            extra.validate(data)

    def test_seal(self):
        data = extra.load()
        data["runs"][0]["final_version"] = 0
        with self.assertRaises(ValueError):
            extra.validate(data)
