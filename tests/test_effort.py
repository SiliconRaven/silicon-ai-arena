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
                       "击退擂台", "机器人小队", "元素反应乱斗"):
            self.assertIn("## " + anchor + "\n", report.decode("utf-8"))

    def test_separate_price_bases_and_unique_sessions(self):
        groups = effort.grouped(self.data)
        self.assertEqual(sum(map(len, groups.values())), 176)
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
