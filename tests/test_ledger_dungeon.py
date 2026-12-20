"""Offline checks for final scores and schedule integrity."""
import gzip
import json
import unittest
from unittest.mock import patch

from arena import ledger_dungeon as dungeon


class DungeonLedgerTests(unittest.TestCase):
    def test_published_season(self):
        self.assertEqual(dungeon.verify(), {'2 人局': 1000, '4 人局': 1020, '6 人局': 1020,
                                           '8 人局': 960, '10 人局': 1000})
        ref = json.loads(dungeon._checked('standings.json'))
        winner = ref['table'][0]
        self.assertEqual((winner['player'], winner['score'], winner['wins'], winner['games']),
                         ('astra', 98.26, 1113, 2988))
        self.assertEqual(ref['by_size']['2'][0]['score'], 104.49)

    def test_pinned_files(self):
        for name in dungeon.DATA_HASHES:
            with self.subTest(name=name), patch.dict(dungeon.DATA_HASHES, {name: '0' * 64}):
                with self.assertRaisesRegex(ValueError, 'SHA-256'):
                    dungeon.verify()

    def test_recalculation_rejects_bad_scores_rotation_and_incomplete_schedule(self):
        files = {name: dungeon._checked(name) for name in dungeon.DATA_HASHES}
        lines = gzip.decompress(files['matches.jsonl.gz']).splitlines()
        first, second = map(json.loads, lines[:2])
        self.assertEqual(first['seed'], 2005077967)
        self.assertEqual(first['winner'], 'sol')
        for label, index, row, message in (
            ('score', 0, dict(first, scores=first['raw_scores']), '换算分'),
            ('rotation', 1, dict(first, id=second['id'], rotation=1), '轮换'),
            ('duplicate', 1, first, '赛程'),
            ('missing', 0, None, '不完整'),
        ):
            with self.subTest(case=label):
                altered = list(lines)
                if row is None:
                    altered.pop()
                else:
                    altered[index] = json.dumps(row).encode()
                files['matches.jsonl.gz'] = gzip.compress(b'\n'.join(altered), compresslevel=1)
                with patch.object(dungeon, '_checked', side_effect=files.__getitem__):
                    with self.assertRaisesRegex(ValueError, message):
                        dungeon.verify()

    def test_standings_are_recalculated(self):
        files = {name: dungeon._checked(name) for name in dungeon.DATA_HASHES}
        table = json.loads(files['standings.json'])
        table['table'][0]['score'] += 0.01
        files['standings.json'] = json.dumps(table).encode()
        with patch.object(dungeon, '_checked', side_effect=files.__getitem__):
            with self.assertRaisesRegex(ValueError, '复算结果'):
                dungeon.verify()
