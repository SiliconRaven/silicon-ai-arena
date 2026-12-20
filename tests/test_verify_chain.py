"""Offline tests. Never compile or start an entrant."""
import contextlib
import hashlib
import io
import json
from pathlib import Path
import shutil
import tempfile
import unittest
from unittest.mock import patch

from arena import chain_match, native_match, verify_chain as chain


class ChainScorebookTest(unittest.TestCase):
    def test_complete_table_without_compiler(self):
        output = io.StringIO()
        with patch.object(chain, 'rerun') as run, contextlib.redirect_stdout(output):
            chain.main([])
        run.assert_not_called()
        lines = output.getvalue().splitlines()
        self.assertEqual(len(lines), 18)
        self.assertIn('GPT-6.3 Astra', lines[1])
        self.assertIn('33096.1764', lines[1])
        self.assertIn('Doubao Seed Evolving', lines[16])
        self.assertIn('58,240 场、16 人的复算结果与正式榜一致', lines[-1])

    def test_invalid_match_never_runs(self):
        with patch.object(chain, 'rerun') as run, contextlib.redirect_stderr(io.StringIO()):
            for value in ('m58240', 'm0001', 'M00001', '../m00000', ''):
                with self.subTest(value=value), self.assertRaises(SystemExit) as exc:
                    chain.main(['--match', value])
                self.assertNotEqual(exc.exception.code, 0)
        run.assert_not_called()

    def test_each_pinned_file_rejects_tampering(self):
        with tempfile.TemporaryDirectory() as tmp:
            data = Path(tmp) / 'data'
            shutil.copytree(chain.DATA, data)
            with patch.object(chain, 'DATA', data):
                for name in chain.DATA_HASHES:
                    path = data / name
                    saved = path.read_bytes()
                    path.write_bytes(saved + b' ')
                    with self.subTest(name=name), self.assertRaisesRegex(ValueError, 'SHA-256'):
                        chain.verify()
                    path.write_bytes(saved)

            first = json.loads((data / 'players.json').read_bytes())[0]
            source = Path(tmp) / 'entrants' / first['id'] / 'bot.cpp'
            source.parent.mkdir(parents=True)
            source.write_bytes(chain.source(first) + b' ')
            with patch.object(chain, 'GAME', Path(tmp)), self.assertRaisesRegex(ValueError, 'bot.cpp'):
                chain.verify()

    def test_recalculation_rejects_incorrect_standings_even_with_updated_digest(self):
        with tempfile.TemporaryDirectory() as tmp:
            data = Path(tmp) / 'data'
            shutil.copytree(chain.DATA, data)
            path = data / 'standings.json'
            official = json.loads(path.read_bytes())
            official['table'][0]['wins'] -= 1
            path.write_bytes(json.dumps(official).encode())
            digest = hashlib.sha256(path.read_bytes()).hexdigest()
            with patch.object(chain, 'DATA', data), patch.dict(chain.DATA_HASHES, {'standings.json': digest}):
                with self.assertRaisesRegex(ValueError, '复算结果与正式榜不符'):
                    chain.verify()

    def test_rematch_uses_historical_seats_seed_map_and_displays_differences(self):
        _, players, row = chain.verify('m00001')
        self.assertEqual(row['scores'], [0, 1.1667, 2, 0.3333])
        self.assertEqual(row['winner'], 2)
        previous = Path.cwd()
        staged = []

        def fake_build(folder, cache, *, include, entry):
            self.assertTrue((folder / entry).is_file())
            self.assertTrue((include / 'engine.hpp').is_file())
            staged.append(folder)
            return cache / folder.name

        async def fake_match(setup, names, rules, field, seed):
            self.assertEqual((field['id'], seed), ('meadow_village', 20000))
            self.assertEqual(names, ['Kimi K3.1 Pro', 'Gemini 4 Neon', 'Claude Fable 5.2', 'DeepSeek Flash'])
            self.assertEqual([p.name for p in staged], ['native', 'kimi', 'neon', 'fable', 'deepseek'])
            self.assertEqual(Path.cwd(), staged[0].parent)
            return {'RSLT': {'winner': 1, 'ranks': [1, 2, 3, 0],
                             'scores': {'0': 0, '1': 2, '2': 1.1667, '3': 0.3333}, 'faults': []}}

        output = io.StringIO()
        with patch.object(native_match, 'build_program', fake_build), patch.object(chain_match, 'run_match', fake_match):
            with contextlib.redirect_stdout(output):
                chain.rerun(row, players)
        self.assertEqual(Path.cwd(), previous)
        self.assertFalse(staged[0].exists())
        self.assertIn('胜者 Claude Fable 5.2', output.getvalue())
        self.assertIn('胜者 Gemini 4 Neon', output.getvalue())
        self.assertIn('单局差异为胜者、得分、名次顺序', output.getvalue())


if __name__ == '__main__':
    unittest.main()
