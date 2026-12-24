"""元素反应乱斗团队赛的离线核对。"""
import gzip
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from arena import ledger_element_teams as teams


class ElementTeamsLedgerTests(unittest.TestCase):
    def test_complete_ledger_and_published_board(self):
        self.assertEqual(teams.verify(), {'元素团队赛循环赛 · 3v3': 840, '元素团队赛循环赛 · 3v3v3v3': 280,
                                          '元素团队赛决赛 · 3v3': 140})
        data = json.loads((teams.DATA / 'standings.json').read_bytes())
        league = data['stages']['league']
        self.assertEqual([(t['id'], t['score'], t['wins'], t['knockouts']) for t in league['table']],
                         [('yellow', 112.17, 394, 1893), ('green', 108.25, 367, 1840),
                          ('blue', 79.64, 212, 1170), ('red', 63.05, 147, 969)])
        final = data['stages']['final']
        self.assertEqual([(t['id'], t['score'], t['wins'], t['knockouts']) for t in final['table']],
                         [('green-final', 101.48, 80, 266), ('yellow-final', 84.36, 60, 249)])
        page = (teams.ROOT / 'results/element-teams.md').read_text(encoding='utf-8')
        names = {t['id']: t['name'].removesuffix('决赛版') for t in data['teams']}
        for group in (league, *league['formats'].values(), final):
            for row in group['table']:
                self.assertIn(f"| {row['rank']} | {names[row['id']]} | ", page)
                self.assertIn(f"{row['score']:.2f}", page)
        for row in league['players'] + final['players']:
            self.assertIn(f"| {row['knockouts']:,} | {row['damage']:.1f} | {row['taken']:.1f} |", page)

    def test_deterministic_archive_and_corruption(self):
        with tempfile.TemporaryDirectory() as tmp:
            for name in teams.DATA_HASHES:
                raw = (teams.DATA / name).read_bytes()
                if name.endswith('.gz'):
                    self.assertEqual(raw[4:8], bytes(4))
                (Path(tmp) / name).write_bytes(raw + b' ')
                with patch.object(teams, 'DATA', Path(tmp)), self.assertRaisesRegex(ValueError, 'SHA-256'):
                    teams._checked(name)

    def test_invalid_fixtures_and_results(self):
        with gzip.open(teams.DATA / 'league.jsonl.gz', 'rb') as stream:
            row = json.loads(next(stream))
        check = lambda row, seen: teams._check_match(row, 'league-m00000', ('meadow',), range(4), seen)
        seen = set()
        check(row, seen)
        with self.assertRaisesRegex(ValueError, '重复'):
            check(row, seen)
        for change in ({'teams': [0, 0, 1, 2]}, {'teams': [0, 1, 2]}, {'teams': [0, 1, 2, 4]}, {'corners': [0, 1, 2, 2]},
                       {'winner_side': 1}, {'places': [1, 1, 2, 3]}, {'knockouts': [0, 0, 0, 0]}, {'map': 'moon'},
                       {'scores': [0.0] * 4}, {'players': row['players'][:-1]}, {'private': 'not permitted'}):
            with self.subTest(change=change), self.assertRaises(ValueError):
                check(row | change, set())


if __name__ == '__main__':
    unittest.main()
