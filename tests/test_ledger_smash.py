from collections import Counter
import gzip
import json
import math
import unittest
from unittest.mock import patch

from arena import ledger_knockback as shared
from arena import ledger_smash as smash


class SmashLedgerTests(unittest.TestCase):
    def test_round_two_recomputes(self):
        self.assertEqual(smash.verify(), {"全明星大乱斗第二轮": 2640})

    def test_score_uses_double_kill_weight(self):
        # The same games under the knockback multiplier must not match the official points.
        ref = json.loads((smash.DATA / "standings.json").read_bytes())
        rows = map(json.loads, gzip.decompress((smash.DATA / "r2.jsonl.gz").read_bytes()).splitlines())
        with self.assertRaisesRegex(ValueError, "正式榜"):
            shared._verify_round(rows, ref["rounds"]["r2"], set(ref["players"]), {4}, 1, ref["bt_anchor"])

    def test_bt_draw_prior(self):
        # Two wins plus the one virtual draw produce effective odds of 2.5 to 0.5.
        ratings = shared._ratings({"a", "b"}, "b", Counter({("a", "b"): 2}))
        self.assertAlmostEqual(ratings["a"], 400 * math.log10(5))
        self.assertEqual(ratings["b"], 0)

    def test_corrupted_ledger_rejected_before_decompression(self):
        reference = (smash.DATA / "standings.json").read_bytes()
        with patch("pathlib.Path.read_bytes", side_effect=[reference, b"broken"]):
            with self.assertRaisesRegex(ValueError, "r2.jsonl.gz"):
                smash.verify()
