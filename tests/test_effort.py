"""Check the offline public coding-usage report without running any player."""
from decimal import Decimal
import hashlib
import unittest

from selftest import render_effort as effort


class EffortTests(unittest.TestCase):
    def setUp(self):
        self.data = effort.read(effort.SOURCE)

    def test_published_report_matches_records(self):
        sha = hashlib.sha256(effort.SOURCE.read_bytes()).hexdigest()
        report = effort.render(self.data, sha)
        self.assertEqual(effort.REPORT.read_bytes(), report)
        for anchor in ("链球大战", "链球番外", "跨届挑战", "机甲大战", "推车护送", "全明星大乱斗",
                       "击退擂台", "机器人小队", "元素反应乱斗", "元素反应乱斗团队赛", "基地攻防"):
            self.assertIn("## " + anchor + "\n", report.decode("utf-8"))

    def test_separate_price_bases_and_unique_sessions(self):
        groups = effort.grouped(self.data)
        self.assertEqual(sum(map(len, groups.values())), 214)
        self.assertEqual(len(groups["mech"]), 32)
        self.assertEqual(len(groups["extra"]), 25)
        self.assertEqual(effort.total(groups["extra"], "tokens"), 536410444)
        self.assertEqual(effort.money(groups["extra"]), "≈ 110.6954")
        self.assertEqual(effort.money(groups["extra"], billed=True), "8.1338")
        self.assertEqual(effort.money(groups["dungeon"]), "≈ 43.33–78.84")
        self.assertEqual(effort.tokens(groups["chain"]), "† 981,433,999")
        self.assertEqual(effort.money(groups["smash"]), "† 120.51")
        self.assertEqual(effort.tokens([self.data["smash"]["r1"]["kimi-r2"]]), "≥ 1,450 万")

    def test_element_totals_exclude_helium_and_preserve_rounding(self):
        official = effort.grouped(self.data)["element"]
        self.assertEqual(len(official), 24)
        self.assertEqual(effort.total(official, "tokens"), 1105510331)
        self.assertEqual(effort.total(official, "cacheRead"), 1090412298)
        self.assertEqual(effort.total(official, "usd").quantize(Decimal(".01")), Decimal("359.98"))
        r1, r2 = (self.data["element"][stage] for stage in ("r1", "r2"))
        self.assertEqual(sum(round(r1[k]["usd"] + r2[k]["usd"], 2) for k in r2), Decimal("360.00"))
        self.assertNotIn(r1["helium"], official)
        self.assertNotIn(r1["opus56"], official)
        self.assertEqual(effort.money([r1["opus56"]]), "≈ 11.01")
        self.assertEqual(effort.money([r2["fable"]]), "≈ 12.78")
        self.assertEqual(effort.money([r1["helium"]]), "≥ 12.48")
        self.assertEqual(r1["step"]["tokens"] + r2["step"]["tokens"], 173712320)

    def test_team_season_counts_each_round_once(self):
        rows = effort.grouped(self.data)["element-teams"]
        self.assertEqual(len(rows), 18)
        self.assertEqual({stage: len(group) for stage, group in self.data["element-teams"].items()},
                         {"league": 12, "final": 6})
        self.assertEqual(effort.money([self.data["element-teams"]["final"]["doubao"]]), "≈ 1.84")
        self.assertEqual(effort.tokens([self.data["element-teams"]["league"]["neon"]]), "≥ 92,999,840")
        records = effort.read(effort.ROOT / "coding/records/element-teams.json")
        self.assertEqual([(r["stage"], r["player"]) for r in records],
                         [(effort.STAGES[stage], key) for stage, group in self.data["element-teams"].items()
                          for key in group])

    def test_siege_leaves_unreported_usage_open(self):
        rows = effort.grouped(self.data)["siege"]
        coding, deploy = (self.data["siege"][stage] for stage in ("coding", "deploy"))
        self.assertEqual((len(rows), len(effort.reported(rows))), (20, 19))
        self.assertIsNone(deploy["astra"]["tokens"])
        self.assertEqual((effort.tokens([deploy["astra"]]), effort.money([deploy["astra"]])), ("—", "—"))
        # What is known still adds up, marked as a lower bound.
        both = [coding["astra"], deploy["astra"]]
        self.assertEqual((effort.tokens(both), effort.money(both)), ("† 66,715,919", "† 34.36–66.21"))
        self.assertEqual(effort.tokens([deploy["sol"]]), "≈ 127,824,260")
        records = effort.read(effort.ROOT / "coding/records/siege.json")
        self.assertEqual([(r["stage"], r["player"]) for r in records],
                         [(effort.STAGES[stage], key) for stage in ("coding", "deploy") for key in coding])
        for value in (0, 1):
            deploy["astra"]["tokens"] = value
            with self.assertRaises(ValueError):
                effort.validate(self.data)

    def test_refuse_drift_in_reuse_flags_coverage_or_breakdown(self):
        for game, stage, key, field, value in (
            ("chain-rematch", "h2", "minimax-side", "usd", 99),
            ("chain-12p", "h1", "minimax", "tokens", 1),
            ("element", "r1", "helium", "unranked", False),
            ("element", "r2", "astra", "cacheRead", 7),
            ("smash", "r1", "sol-r2", "tokens", -1),
        ):
            with self.subTest(game=game, key=key):
                row = self.data[game][stage][key]
                previous = row[field]
                row[field] = value
                with self.assertRaises(ValueError):
                    effort.validate(self.data)
                row[field] = previous
        del self.data["mech"]["team1"]["qmodel_latest"]
        with self.assertRaises(ValueError):
            effort.validate(self.data)
