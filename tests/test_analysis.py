"""Check the public evidence behind the worked examples. No contestant code runs."""
from collections import Counter
import gzip
import json
from pathlib import Path
import unittest

from analysis import GAMES
from analysis.datasets import load_records


ROOT = Path(__file__).resolve().parents[1]


def matches(path):
    with gzip.open(ROOT / 'results' / path) as stream:
        yield from map(json.loads, stream)


class AnalysisExamples(unittest.TestCase):
    def test_sensitivity_examples(self):
        data = [row for game in GAMES for row in load_records(game, 'sensitivity')]
        self.assertEqual(len(data), 2351)
        for row in data:
            self.assertEqual(row['record_type'], 'exclusion')
            for key in ('removed_games', 'moved_count', 'max_shift'):
                self.assertIs(type(row[key]), int)
            for key in ('first_score', 'second_score'):
                self.assertIn(type(row[key]), (int, float))
        self.assertEqual(len({r['board'] for r in data}), 24)
        self.assertEqual(Counter(r['dimension'] for r in data), {'map': 2142, 'opponent': 209})
        self.assertEqual(len({(r['board'], r['dimension'], r['excluded']) for r in data}), len(data))
        leaders = {}
        flips = []
        for r in data:
            if r['dimension'] == 'map':
                self.assertEqual(leaders.setdefault(r['board'], r['first']), r['first'])
        for r in data:
            if r['dimension'] == 'opponent' and r['first'] != leaders[r['board']]:
                flips.append((r['board'], r['excluded'], r['removed_games'], r['first']))
        self.assertCountEqual(flips, [
            ('机器人 4 人', 'qwen', 408, 'sol'),
            ('机甲个人综合', 'doubao+fable', 2064, 'sol'),
        ])

    def test_why_the_most_wins_did_not_win_the_table(self):
        index = json.loads((ROOT / 'results/ledgers/chain/index.json').read_bytes())
        a, b = index['standings']['ep1-h1']['table'][:2]
        self.assertEqual((a['team_idx'], b['team_idx']), (10, 11))
        self.assertEqual(b['wins'] - a['wins'], 572)
        self.assertAlmostEqual(a['score'] - b['score'], 720.8571)
        ka, kb = index['kills_by_team']['ep1-h1'][10:12]
        self.assertEqual((ka[0] - kb[1], ka[1] - kb[0]), (1638, 1640))

    def test_case_ids_and_seat_level_incidents(self):
        row = next(r for r in matches('chain-h2/matches.jsonl.gz') if r['id'] == 'm00035')
        self.assertEqual((row['seats'][0], row['winner'], row['scores'][0], row['faults'][0]),
                         (11, 0, 2.5, 0))
        ledgers = {}
        for phase, errors, examples in (
            ('r1', 20, {'6p-004-01-2': (2, 24)}),
            ('r2', 6, {'4p-050-01-1': (1, 23), '4p-050-01-2': (4, 0)}),
        ):
            rows = {r['id']: r for r in matches(f'ledgers/knockback/{phase}.jsonl.gz')}
            ledgers[phase] = rows
            events = [r['program_errors'][r['seats'].index('kimi')] for r in rows.values()
                      if 'kimi' in r['seats']]
            self.assertEqual((sum(events), max(events)), (errors, 1))
            for mid, expected in examples.items():
                r = rows[mid]
                seat = r['seats'].index('kimi')
                self.assertEqual((r['ranks'][seat], r['scores'][seat]), expected)
                self.assertEqual((r['faults'][seat], r['program_errors'][seat]), (0, 1))
        rows = ledgers['r2']
        sample = rows['4p-027-01-1']
        self.assertEqual(sample['previous_attempt'], 'failed')
        self.assertFalse(any(sample['program_errors'] + sample['faults']))
        self.assertEqual(rows['4p-050-01-1']['seed'], rows['4p-050-01-2']['seed'])
        self.assertCountEqual(rows['4p-050-01-1']['seats'], rows['4p-050-01-2']['seats'])

    def test_escort_status_matches_the_earlier_mask(self):
        # Replay value supplied by the historical case study. The source and final score are public.
        source = (ROOT / 'games/ai-escort/entrants/qwen/bot.cpp').read_text(encoding='utf-8')
        prefix = '// @escort-signal '
        entries = [json.loads(line[len(prefix):]) for line in source.splitlines() if line.startswith(prefix)]
        signal = 14393924
        self.assertEqual((signal >> 22) & 3, 3)
        self.assertFalse(any('mask' not in e and e['word'] == signal for e in entries))
        matches_by_mask = [e for e in entries if 'mask' in e and signal & e['mask'] == e['word']]
        self.assertIn('偷电', matches_by_mask[0]['text'])
        self.assertIn('残血', matches_by_mask[-1]['text'])
        team = next(r for r in matches('ledgers/escort/matches.jsonl.gz') if r['id'] == 'M01')['teams']['Claude']
        self.assertEqual((team['rank'], team['points']), (2, 15))
