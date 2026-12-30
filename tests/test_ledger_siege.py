"""基地攻防第一期的离线核对。"""
import copy
import gzip
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from analysis import siege as report
from arena import ledger_siege as siege


class SiegeLedgerTests(unittest.TestCase):
    def setUp(self):
        self.reference = json.loads((siege.DATA / 'standings.json').read_bytes())
        with gzip.open(siege.DATA / 'matches.jsonl.gz', 'rb') as stream:
            self.rows = [json.loads(line) for line in stream]

    def test_complete_ledger_and_published_board(self):
        self.assertEqual(siege.verify(), {'基地攻防第一期': 270})
        table = self.reference['table']
        self.assertEqual([(r['rank'], r['id'], r['score']) for r in table],
                         [(1, 'astra', 85.08), (2, 'opus', 72.87), (3, 'neon', 70.37), (4, 'sol', 66.98), (5, 'sonnet', 50.06),
                          (6, 'helium', 46.71), (7, 'kimi', 36.44), (8, 'deepseek', 27.73), (9, 'minimax', 23.4), (10, 'doubao', 20.36)])
        page = (siege.ROOT / 'results/siege.md').read_text(encoding='utf-8')
        names = {p['id']: p['name'] for p in self.reference['players']}
        for r in table:
            self.assertIn(f"| {r['rank']} | {names[r['id']]} | {r['score']:.2f} | {r['attack']:.2f} | {r['defense']:.2f} "
                          f"| {r['breaches']}/27 | {r['holds']}/27 |", page)
            cells = [next(m for m in board if m['id'] == r['id']) for board in self.reference['by_map'].values()]
            self.assertIn(f"| {names[r['id']]} | " + ' | '.join(
                f"{c['score']:.2f}（{c['attack']:.2f} / {c['defense']:.2f}）" for c in cells) + ' |', page)

    def test_contestants_match_the_published_hand_ins(self):
        roster = json.loads((siege.ROOT / 'games/ai-siege/entrants/roster.json').read_bytes())
        self.assertEqual({r['id']: (r['name'], r['rank']) for r in roster},
                         {p['id']: (p['name'], next(r['rank'] for r in self.reference['table'] if r['id'] == p['id']))
                          for p in self.reference['players']})

    def test_deterministic_archive_and_corruption(self):
        with tempfile.TemporaryDirectory() as tmp:
            for name in siege.DATA_HASHES:
                raw = (siege.DATA / name).read_bytes()
                if name.endswith('.gz'):
                    self.assertEqual(raw[4:8], bytes(4))
                (Path(tmp) / name).write_bytes(raw + b' ')
                with patch.object(siege, 'DATA', Path(tmp)), self.assertRaisesRegex(ValueError, 'SHA-256'):
                    siege._checked(name)

    def test_invalid_fixtures_and_results(self):
        breach = next(i for i, r in enumerate(self.rows) if r['reason'] == 'breach')
        held = next(i for i, r in enumerate(self.rows) if r['reason'] == 'time' and r['core_hp'] < 8400)
        changes = [(0, {'map': 'moon'}), (0, {'seed': 7}), (0, {'attacker': self.rows[0]['defender']}), (0, {'private': 1}),
                   (breach, {'attack_spent': self.rows[breach]['attack_spent'] - 10}), (breach, {'tick': 1}),
                   (breach, {'core_hp': 1}), (breach, {'attack': 85.1234, 'defense': 14.8766}), (held, {'defense': 100.0}),
                   (held, {'attack': 99.0, 'defense': 1.0}), (held, {'core_hp': 8400}), (held, {'tick': 2000})]
        for index, change in changes:
            rows = copy.copy(self.rows)
            rows[index] = rows[index] | change
            with self.subTest(change=change), self.assertRaises(ValueError):
                siege.recalculate(rows, self.reference)
        with self.assertRaisesRegex(ValueError, '过多或不足'):
            siege.recalculate(self.rows[:-1], self.reference)

    def test_analysis_page_matches_the_ledger(self):
        self.assertEqual(report.REPORT.read_text(encoding='utf-8'), report.render())
        # A whole half leaves both sides, and the weights of attack and defense stay equal.
        board = report.Siege('t', {'a': 75.0, 'b': 25.0})
        for attacker, defender, attack in (('a', 'b', 90.0), ('b', 'a', 40.0)):
            board.add_half(dict(map=attacker, attacker=attacker, defender=defender, attack=attack, defense=100 - attack))
        self.assertEqual({p: s[0] for p, s in board.check().items()}, {'a': 75.0, 'b': 25.0})
        self.assertIsNone(board.rank(('map', 'a')))

    def test_equal_scores_share_a_rank(self):
        rows = [dict(attacker=a, defender=b, attack=50.0, defense=50.0, reason='time') for a, b in ('xy', 'yx')]
        self.assertEqual([r['rank'] for r in siege._table(['x', 'y'], rows)], [1, 1])


if __name__ == '__main__':
    unittest.main()
