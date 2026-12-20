import gzip
import json
import unittest
from collections import Counter
from unittest.mock import patch

from arena import ledger_knockback as kb


class KnockbackLedgerTests(unittest.TestCase):
    def test_rounds_recompute_including_all_sizes_and_combined_table(self):
        self.assertEqual(kb.verify(), {"击退擂台第一轮": 3000, "击退擂台第二轮": 3000})

    def test_failed_and_abandoned_attempts_are_not_extra_games(self):
        rows = list(map(json.loads, gzip.decompress((kb.DATA / "r2.jsonl.gz").read_bytes()).splitlines()))
        self.assertEqual(len({x["id"] for x in rows}), 3000)
        self.assertEqual(Counter(x.get("previous_attempt") for x in rows),
                         Counter({None: 2848, "failed": 149, "abandoned": 3}))
        ref = json.loads((kb.DATA / "standings.json").read_bytes())
        next(x for x in rows if "previous_attempt" in x).pop("previous_attempt")
        with self.assertRaisesRegex(ValueError, "补赛"):
            kb._verify_round(rows, ref["rounds"]["r2"], set(ref["players"]), {4, 6, 8}, 1, "deepseek")

    def test_duplicate_and_invalid_rows(self):
        row = json.loads(gzip.decompress((kb.DATA / "r1.jsonl.gz").read_bytes()).splitlines()[0])
        players = set(row["seats"])
        with self.assertRaisesRegex(ValueError, "重复"):
            kb._verify_round([row, row], {}, players, {4, 6, 8}, 1, "deepseek")
        with self.assertRaisesRegex(ValueError, "名次"):
            kb._check_match(dict(row, ranks=[1] * len(players)), players, {4, 6, 8})
        row["scores"][0] += 1
        with self.assertRaisesRegex(ValueError, "原始得分"):
            kb._check_match(row, players, {4, 6, 8})

    def test_reference_hash_is_pinned(self):
        with patch.object(kb, "STANDINGS_SHA256", "0" * 64), self.assertRaisesRegex(ValueError, "SHA-256"):
            kb.verify()
