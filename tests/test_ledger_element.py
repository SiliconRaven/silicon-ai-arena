"""元素反应乱斗正式赛和增补赛的离线核对。"""
import gzip
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from arena import ledger_element as element


class ElementLedgerTests(unittest.TestCase):
    def test_complete_ledgers_and_unranked_supplement(self):
        counts = element.verify()
        self.assertEqual(counts.pop('元素 Helium 补充（不排名）'), 44736)
        self.assertEqual(counts.pop('元素 Claude Opus 5.6 补充（不排名）'), 29016)
        self.assertEqual(counts, {'元素第一轮': 43560, '元素第二轮': 114840})
        data = json.loads((element.DATA / 'standings.json').read_bytes())
        self.assertEqual([p['id'] for p in data['players'][12:]], ['helium', 'opus56'])
        late = {'helium': [114.07, 124.6, 115.85, 101.78], 'opus56': [120.71, 118.63, 124.18, 119.33]}
        for stage, record in data['stages'].items():
            groups = [record, *record['formats'].values()]
            if stage in late:
                self.assertEqual([g['table'][0]['score'] for g in groups], late[stage])
                for group in groups:
                    self.assertEqual([(t['id'], t['rank']) for t in group['table']], [(stage, None)])
            else:
                for group in groups:
                    self.assertEqual([r['rank'] for r in group['table']], list(range(1, 13)))
                    self.assertFalse(late.keys() & {r['id'] for r in group['table']})

    def test_deterministic_archives_and_corruption(self):
        with tempfile.TemporaryDirectory() as tmp:
            for name in element.DATA_HASHES:
                raw = (element.DATA / name).read_bytes()
                if name.endswith('.gz'):
                    self.assertEqual(raw[4:8], bytes(4))
                (Path(tmp) / name).write_bytes(raw + b' ')
                with patch.object(element, 'DATA', Path(tmp)), self.assertRaisesRegex(ValueError, 'SHA-256'):
                    element._checked(name)

    def test_invalid_fixtures_and_results(self):
        with gzip.open(element.DATA / 'r1.jsonl.gz', 'rb') as stream:
            row = json.loads(next(stream))
        seen = set()
        element._check_match(row, 'r1-m00000', None, seen)
        with self.assertRaisesRegex(ValueError, '重复'):
            element._check_match(row, row['id'], None, seen)
        with self.assertRaisesRegex(ValueError, '座位'):
            element._check_match(row, row['id'], 12, set())
        with self.assertRaisesRegex(ValueError, '座位'):
            element._check_match(row | {'seats': [13, 12]}, row['id'], 12, set())
        element._check_match(row | {'seats': [13, 12]}, row['id'], 13, set())
        for change in ({'seats': [0, 0]}, {'seats': [12, 0]}, {'winner_seat': 0}, {'places': [1, 1]},
                       {'knockouts': [0, 0]}, {'scores': [0, 169.99]}, {'private': 'not permitted'}):
            with self.subTest(change=change), self.assertRaises(ValueError):
                element._check_match(row | change, row['id'], None, set())
