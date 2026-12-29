"""Full local CLI contract. Run explicitly to include the C++ builds and real practice matches."""
import asyncio
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

from arena import ROOT, audit, public_match


class GameContract(unittest.TestCase):
    def cli(self, *args):
        result = subprocess.run([sys.executable, '-m', *args], cwd=ROOT, capture_output=True,
                                encoding='utf8', env={**os.environ, 'PYTHONIOENCODING': 'utf8'}, timeout=600)
        self.assertEqual(result.returncode, 0, result.stderr[-1000:])
        return result.stdout

    def failure(self, doc, pattern):
        with self.assertRaisesRegex(ValueError, pattern):
            asyncio.run(audit.verify(doc))

    def test_worker_exit(self):
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / 'bot.cpp').write_text('int main() { return 0; }\n', encoding='utf8')
            output = self.cli('arena.public_match', '--game', 'knockback', '--bot', tmp, '--games', '1',
                              '--seed', '4', '--opponents', 'striker', 'warden', 'roamer', '--audit')
        folder = re.search(r'"output": "([a-f0-9]+)"', output)[1]
        path = ROOT / 'output' / folder / '0001.json'
        doc = json.loads(path.read_bytes())
        steps = doc['AUDIT']['steps']
        self.assertTrue(any(0 in row['faults'] for row in steps))
        self.assertIsNone(steps[-1]['inputs'][0])
        self.assertNotIn(tmp, json.dumps(doc))
        # The submission no longer exists when the CLI checks the fallback.
        self.cli('arena.audit', str(path))
        last = steps[-1]
        last['inputs'][0] = dict(status='ok', order={})
        last['inputsSha256'][0] = audit.digest(last['inputs'][0])
        self.failure(doc, f'turn={len(steps)-1} ')

    def exercise(self, name):
        output = self.cli('arena.play', name, '--audit')
        path = ROOT / re.search(r'arena\.audit "(.*?)"', output)[1]
        doc = json.loads(path.read_bytes())
        trace = doc['AUDIT']
        self.assertEqual(trace['game'], name)
        self.assertEqual(trace['schema'], audit.SCHEMA)
        self.assertNotIn('records', doc)
        if path.with_suffix('.html').exists():
            self.assertNotIn(audit.SCHEMA, path.with_suffix('.html').read_text(encoding='utf8'))
        turns = len(trace['steps'])
        self.assertIn(f'共 {turns} 回合', self.cli('arena.audit', str(path)))
        print(f'{name} {turns} decisions', flush=True)
        step = trace['steps'][0]
        seat = next(i for i, value in enumerate(step['obsSha256']) if value is not None)
        saved = step['obsSha256'][seat]
        step['obsSha256'][seat] = ''
        self.failure(doc, 'turn=0 .*obsSha256')
        step['obsSha256'][seat] = saved

        frames = audit.frames(doc)
        last = frames.pop()
        self.failure(doc, 'FRAM 长度')
        frames.append(last)
        first = frames[1]
        frames[1] = {}
        self.failure(doc, 'turn=0 (FRAM|frames)')
        frames[1] = first

        match = json.loads(path.with_name('summary.json').read_bytes())['matches'][0]
        settlement = trace['settlement']
        for key in ('scores', 'kills', 'ranks'):
            self.assertEqual(settlement[key], match[key])
        trace['settlement'] = {}
        self.failure(doc, 'settlement')
        trace['settlement'] = settlement
        result = trace if name == 'escort' else doc
        key = 'RSLT' if 'RSLT' in doc else 'result'
        saved = result[key]
        result[key] = dict(saved, unexpected=True)
        self.failure(doc, 'result|RSLT')
        result[key] = saved

        # Synchronized truncation can only be detected by a real terminal check.
        frames.pop()
        trace['steps'].pop()
        if 'ACTN' in doc:
            doc['ACTN'].pop()
            doc['RSLT']['turns'] -= 1
        self.failure(doc, 'done')
        if name == 'escort':
            step['inputs'][seat] = 'A1 invalid'
            step['inputsSha256'][seat] = audit.digest(step['inputs'][seat])
            self.failure(doc, 'turn=0 .*裁判拒绝')
        if name in ('knockback', 'mech', 'smash'):
            step['inputs'][seat] = dict(status='timeout', order={'move': 1})
            step['inputsSha256'][seat] = audit.digest(step['inputs'][seat])
            self.failure(doc, r'turn=0 inputs\[\d+\].order')


for game_id in public_match.GAMES:
    setattr(GameContract, 'test_' + game_id.replace('-', '_'), lambda self, name=game_id: self.exercise(name))
