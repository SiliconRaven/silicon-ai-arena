import gzip
import json
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from arena import ledger_chain as chain


class ChainLedgersTest(unittest.TestCase):
    def test_all_seven_boards(self):
        counts = chain.verify()
        self.assertEqual(counts, {
            '第一期上半场': 58240, '第一期下半场': 58240,
            '番外十人上半场': 6720, '番外十人下半场': 6720,
            '番外十二人上半场': 15840, '番外十二人下半场': 15840,
            '跨届挑战': 4032,
        })
        self.assertEqual(sum(counts.values()) - 6720 - 4032, 154880)

    def test_unresolvable_ties_and_invalid_kills(self):
        self.assertEqual(chain._kill_bounds((9, 6, 3, 3), 3), ((1, 2), (1, 1), (0, 0), (0, 1)))
        with self.assertRaises(ValueError):
            chain._kill_bounds((9, 6, 3, 3), 2)

    def test_mismatched_results_and_changed_ledger_are_rejected(self):
        index = json.loads((chain.DATA / 'index.json').read_bytes())
        stage = 'challenge'
        board, blob = chain._load(stage, index)
        board['table'][0]['wins'] -= 1
        with self.assertRaisesRegex(ValueError, '正式榜'):
            chain._recalculate(stage, board, blob, index['kills_by_team'][stage], {})
        with tempfile.TemporaryDirectory() as tmp, patch.object(chain, 'DATA', Path(tmp)):
            (chain.DATA / f'{stage}.jsonl.gz').write_bytes(blob + b' ')
            with self.assertRaisesRegex(ValueError, 'SHA-256'):
                chain._load(stage, index)

    def test_reuse_distinguishes_the_replacement_entrant(self):
        index = json.loads((chain.DATA / 'index.json').read_bytes())
        sides = []
        for stage in ('extra10-h2', 'extra12-h2'):
            board, blob = chain._load(stage, index)
            ids = {t['team_idx']: t['program_id'] for t in board['table']}
            rows = {r['id']: r for r in map(json.loads, gzip.decompress(blob).splitlines())}
            sides.append((ids, rows))
        (old, first), (new, second) = sides
        same = [r for key, r in first.items() if second[key] == r]
        self.assertGreater(len(same), 4032)
        self.assertEqual(sum(all(old[i] == new[i] for i in r['seats']) for r in same), 4032)


if __name__ == '__main__':
    unittest.main()
