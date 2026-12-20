"""Verify the frozen cup without running the native referee or contestants."""
import gzip
import json
import unittest
from unittest.mock import patch

from arena import ledger_escort as escort


class EscortLedgerTests(unittest.TestCase):
    def test_published_cup(self):
        counts = escort.verify()
        self.assertEqual(len(counts), 6)
        self.assertEqual(set(counts.values()), {60})
        ref = json.loads(escort._checked('standings.json'))
        self.assertEqual([(t['team'], t['points']) for t in ref['table']],
                         [('GPT', 9660), ('Gemini', 3457.5), ('Claude', 3082.5)])
        self.assertEqual(len(ref['player_stats']), 12)

    def test_pinned_files(self):
        for name in escort.DATA_HASHES:
            with self.subTest(name=name), patch.dict(escort.DATA_HASHES, {name: '0' * 64}):
                with self.assertRaisesRegex(ValueError, 'SHA-256'):
                    escort.verify()

    def test_tied_second_receives_half_points(self):
        self.assertEqual(escort._result([80.325, 80.325, 100], 80.325), (2, 7.5))
        files = {name: escort._checked(name) for name in escort.DATA_HASHES}
        lines = gzip.decompress(files['matches.jsonl.gz']).splitlines()
        match = json.loads(lines[249])
        self.assertEqual((match['id'], match['map'], match['round']), ('M250', 'bastion', 7))
        for team in ('Claude', 'Gemini'):
            row = match['teams'][team]
            self.assertEqual((row['rank'], row['points']), (2, 7.5))
            row['points'] = 15
        lines[249] = json.dumps(match).encode()
        files['matches.jsonl.gz'] = gzip.compress(b'\n'.join(lines))
        with patch.object(escort, '_checked', side_effect=files.__getitem__):
            with self.assertRaisesRegex(ValueError, 'M250.*积分'):
                escort.verify()

    def test_recalculation_rejects_seat_changes_and_altered_player_totals(self):
        files = {name: escort._checked(name) for name in escort.DATA_HASHES}
        lines = gzip.decompress(files['matches.jsonl.gz']).splitlines()
        first = json.loads(lines[0])
        for case, message in [('spawn', '轮换'), ('slot', '席位'), ('kills', '复算结果')]:
            with self.subTest(case=case):
                match = json.loads(lines[0])
                team = match['teams']['GPT']
                if case == 'spawn':
                    team['spawn'] = first['teams']['Claude']['spawn']
                elif case == 'slot':
                    team['players'].reverse()
                else:
                    team['players'][0]['kills'] += 1
                files['matches.jsonl.gz'] = gzip.compress(b'\n'.join([json.dumps(match).encode(), *lines[1:]]))
                with patch.object(escort, '_checked', side_effect=files.__getitem__):
                    with self.assertRaisesRegex(ValueError, message):
                        escort.verify()
