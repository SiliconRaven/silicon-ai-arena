import json
import unittest

from analysis import practice as unified
from analysis import practice_legacy as practice


class PracticeLegacyTests(unittest.TestCase):
    def setUp(self):
        self.data = json.loads(practice.DATA.read_bytes())

    def test_report_and_coverage(self):
        for slug, title in practice.GAMES.items():
            body = practice.sections(self.data)[title]
            self.assertIn(body, (unified.HERE / slug / "PRACTICE.md").read_text(encoding="utf8"))
        for game, expected in (("mech", (179, 994)), ("knockback", (73, 299))):
            rows = self.data[game]["rows"]
            self.assertEqual(len(rows), len({(r["stage"], r["player"]) for r in rows}))
            changes = [v for r in rows for v in r["changes"] if v["n"]]
            self.assertEqual((len(changes), sum(v["n"] for v in changes)), expected)

    def test_detect_pair_change(self):
        self.data["mech"]["rows"][0]["changes"][0]["points"] += 1
        with self.assertRaises(ValueError):
            practice.validate(self.data)

    def test_detect_repeated_game(self):
        self.data["knockback"]["rows"][0]["counts"]["games"] += 1
        with self.assertRaises(ValueError):
            practice.validate(self.data)
