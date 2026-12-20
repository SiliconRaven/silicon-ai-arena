"""Offline checks for selecting and exporting a coding CLI. The Docker executable is never run."""
from contextlib import ExitStack, redirect_stderr, redirect_stdout
import hashlib
from io import StringIO
import json
import os
from pathlib import Path
import stat
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from arena import coding


class CodingTests(unittest.TestCase):
    def setUp(self):
        stack = ExitStack()
        self.addCleanup(stack.close)
        self.tmp = Path(stack.enter_context(tempfile.TemporaryDirectory())).resolve()
        self.out = StringIO()
        stack.enter_context(redirect_stdout(self.out))
        stack.enter_context(redirect_stderr(self.out))
        self.run_docker = stack.enter_context(patch.object(subprocess, 'run', side_effect=AssertionError))
        self.row = dict(stage='第一轮', player='astra', player_name='GPT-6.2 Astra', round_id='cup1-astra',
                        harness='codex', version='0.172.0', model='gpt-6.2-astra', effort='xhigh',
                        started_utc='2026-12-10T22:09:51+00:00', build_args={'CODEX_VERSION': '0.172.0'})
        self.original = b'FROM local\r\nARG CODEX_VERSION\r\n'
        self.row['recipe'] = 'recipes/modern/' + hashlib.sha256(self.original).hexdigest() + '.Dockerfile'
        self.data = self.tmp / 'coding'
        self.source = self.data / self.row['recipe']
        self.source.parent.mkdir(parents=True)
        self.source.write_bytes(self.original)
        (self.source.parent / 'local.key').write_bytes(b'private')
        (self.data / 'records').mkdir()
        (self.data / 'MODERN_LIMITS.md').write_text('# 新赛条件\n\n按工具查找。\n', encoding='utf-8')
        (self.data / 'LEGACY_LIMITS.md').write_text('# 早期条件\n\n按游戏查找。\n', encoding='utf-8')
        self.save(self.row)

    def save(self, *rows):
        (self.data / 'records/chain.json').write_text(json.dumps(rows, ensure_ascii=False), encoding='utf-8')

    def test_listing_by_id_or_name_and_exact_round_is_read_only(self):
        self.save(self.row, dict(self.row, player='sol', player_name='Sol', round_id='other', version=None,
                                 note='只保留轮次'))
        with patch.object(coding, 'DATA', self.data):
            for args in (['--player', 'ASTRA'], ['--player', 'GPT-6.2'], ['--round', 'cup1-astra']):
                self.out.seek(0)
                self.out.truncate()
                coding.main(['chain', *args])
                for word in ('第一轮', 'GPT-6.2 Astra', 'cup1-astra', 'codex', '0.172.0', 'gpt-6.2-astra',
                             'xhigh', '2026-12-10T22:09:51+00:00', '配方齐全', 'coding/MODERN_LIMITS.md',
                             '不会自动禁用外网搜索或子代理', '不会自动应用赛时的上下文设置'):
                    self.assertIn(word, self.out.getvalue())
                self.assertNotIn('Sol', self.out.getvalue())
            coding.main(['chain'])
            self.assertIn('不可构建', self.out.getvalue())
            self.assertIn('只保留轮次', self.out.getvalue())
            for options in (['--build'], ['--player', 'astra', '--build'], ['--round', 'cup1', '--build'],
                            ['--round', 'CUP1-ASTRA'], ['--round', 'other', '--build'], ['--prepare', 'out'],
                            ['--round', 'cup1-astra', '--bu'], ['--build', '--prepare', 'out']):
                with self.subTest(options=options), self.assertRaises(SystemExit):
                    coding.main(['chain', *options])
        self.run_docker.assert_not_called()

    def test_prepared_directory_and_no_overwrite(self):
        dest = self.tmp / 'new folder'
        args = ['chain', '--round', 'cup1-astra', '--prepare', str(dest)]
        with patch.object(coding, 'DATA', self.data):
            coding.main(args)
            self.assertEqual({p.relative_to(dest).as_posix() for p in dest.rglob('*') if p.is_file()},
                             {'context/Dockerfile', 'build-args.json', 'RUNTIME.md'})
            self.assertEqual((dest / 'context/Dockerfile').read_bytes(), self.original)
            self.assertEqual(json.loads((dest / 'build-args.json').read_bytes()), self.row['build_args'])
            runtime = (dest / 'RUNTIME.md').read_text(encoding='utf-8')
            for word in ('chain', 'cup1-astra', 'codex', '0.172.0', '第一轮', 'GPT-6.2 Astra (astra)',
                         'gpt-6.2-astra | xhigh | 2026-12-10T22:09:51+00:00',
                         'coding/MODERN_LIMITS.md', coding.RUNTIME_NOTE):
                self.assertIn(word, runtime)
            self.assertTrue(runtime.endswith((self.data / 'MODERN_LIMITS.md').read_text(encoding='utf-8')))
            self.assertIn('RUNTIME.md', self.out.getvalue())
            self.assertIn('docker build --tag ai-arena-coding:chain-cup1-astra-', self.out.getvalue())
            self.assertIn('--build-arg CODEX_VERSION=0.172.0 ./context', self.out.getvalue())
            (dest / 'build-args.json').write_bytes(b'keep')
            with self.assertRaises(SystemExit):
                coding.main(args)
            self.assertEqual((dest / 'build-args.json').read_bytes(), b'keep')

    def test_runtime_table_depends_on_game_even_for_reused_recipes(self):
        with patch.object(coding, 'DATA', self.data):
            for game in coding.GAMES:
                # Legacy records can use the exact same Dockerfile as modern records.
                (self.data / 'records' / f'{game}.json').write_text(json.dumps([self.row]), encoding='utf-8')
                limits = 'LEGACY_LIMITS.md' if game in ('mech', 'smash', 'dungeon', 'knockback') else 'MODERN_LIMITS.md'
                dest = self.tmp / game
                self.out.seek(0)
                self.out.truncate()
                coding.main([game, '--round', 'cup1-astra', '--prepare', str(dest)])
                self.assertIn(f'coding/{limits}', self.out.getvalue())
                runtime = (dest / 'RUNTIME.md').read_text(encoding='utf-8')
                self.assertTrue(runtime.endswith((self.data / limits).read_text(encoding='utf-8')))
        self.run_docker.assert_not_called()

    def test_prepare_rejects_linked_or_empty_table_before_export(self):
        limits = self.data / 'MODERN_LIMITS.md'
        dest = self.tmp / 'out'
        args = ['chain', '--round', 'cup1-astra', '--prepare', str(dest)]
        lstat = Path.lstat

        def linked(path):
            return type('Link', (), {'st_mode': stat.S_IFLNK})() if path == limits else lstat(path)

        with patch.object(coding, 'DATA', self.data):
            with patch.object(Path, 'lstat', linked), self.assertRaises(SystemExit):
                coding.main(args)
            self.assertIn('链接', self.out.getvalue())
            self.assertFalse(dest.exists())
            limits.write_bytes(b'')
            with self.assertRaises(SystemExit):
                coding.main(args)
            self.assertIn('为空', self.out.getvalue())
            self.assertFalse(dest.exists())
        self.run_docker.assert_not_called()

    def test_same_recipe_can_repeat_but_player_filter_cannot_hide_conflicts(self):
        self.save(self.row, dict(self.row, stage='续赛'))
        self.run_docker.side_effect = None
        with patch.object(coding, 'DATA', self.data):
            coding.main(['chain', '--round', 'cup1-astra', '--build'])
            self.run_docker.assert_called_once()
            self.save(self.row, dict(self.row, stage='续赛', player='other', player_name='Other', version='0.177.1',
                                     build_args={'CODEX_VERSION': '0.177.1'}))
            with self.assertRaises(SystemExit):
                coding.main(['chain', '--round', 'cup1-astra', '--player', 'astra', '--build'])
            self.assertIn('冲突', self.out.getvalue())
            self.run_docker.assert_called_once()

    def test_only_selected_files_and_pinned_arguments_reach_docker(self):
        dirs = []

        def inspect(command, *, cwd, stdin, env, check):
            self.assertEqual(command[:3], ['docker', 'build', '--tag'])
            self.assertRegex(command[3], r'^ai-arena-coding:chain-cup1-astra-[a-f0-9]{12}$')
            self.assertEqual(command[4:], ['--build-arg', 'CODEX_VERSION=0.172.0', '.'])
            self.assertEqual(stdin, subprocess.DEVNULL)
            self.assertTrue(check)
            self.assertEqual(env['DOCKER_CONTEXT'], 'approved-context')
            self.assertNotIn('OPENAI_API_KEY', env)
            self.assertNotIn('CODEX_VERSION', env)
            dirs.append(cwd)
            self.assertEqual([p.name for p in cwd.iterdir()], ['Dockerfile'])
            self.assertEqual((cwd / 'Dockerfile').read_bytes(), self.original)

        self.run_docker.side_effect = inspect
        with patch.object(coding, 'DATA', self.data), patch.dict(os.environ, DOCKER_CONTEXT='approved-context',
                                                                 OPENAI_API_KEY='local', CODEX_VERSION='latest'):
            coding.main(['chain', '--round', 'cup1-astra', '--build'])
        self.run_docker.assert_called_once()
        self.assertIn('coding/MODERN_LIMITS.md', self.out.getvalue())
        self.assertIn(coding.RUNTIME_NOTE, self.out.getvalue())
        self.assertIn('docker run --rm -it', self.out.getvalue())
        self.assertFalse(dirs[0].exists())

    def test_missing_or_unexpected_inputs_and_links_are_rejected(self):
        args = ['chain', '--round', 'cup1-astra', '--build']
        with patch.object(coding, 'DATA', self.data):
            for changes in ({'recipe': None}, {'recipe': '../other.Dockerfile'}, {'recipe': str(self.source)},
                            {'recipe': self.row['recipe'].replace('modern/', 'modern/../modern/')},
                            {'build_context': {'extra.py': 'recipes/modern/extra.py'}}, {'build_args': None},
                            {'build_args': {'CODEX_VERSION': 'latest'}}, {'version': None}, {'version': '1; echo bad'},
                            {'build_args': {'CODEX_VERSION': '0.172.0', 'API_KEY': 'private'}}):
                self.save(self.row | changes)
                with self.subTest(changes=changes), self.assertRaises(SystemExit):
                    coding.main(args)
            self.save(self.row)
            # Simulate the filesystem's junction bit even on Windows hosts without symlink privileges.
            lstat = Path.lstat

            def linked(path):
                st = lstat(path)
                if path == self.source.parent:
                    return type('Junction', (), {'st_mode': stat.S_IFDIR, 'st_file_attributes': 0x400})()
                return st

            with patch.object(Path, 'lstat', linked), self.assertRaises(SystemExit):
                coding.main(args)
            self.assertIn('链接', self.out.getvalue())
            self.source.write_bytes(b'changed')
            with self.assertRaises(SystemExit):
                coding.main(args)
            self.assertIn('摘要不符', self.out.getvalue())
        self.run_docker.assert_not_called()

    def test_real_archived_agy_helper_and_version_pin_without_docker(self):
        rows = json.loads((coding.DATA / 'records/chain.json').read_bytes())
        row = next(r for r in rows if r['harness'] == 'agy')
        dest = self.tmp / 'agy'
        coding.main(['chain', '--round', row['round_id'], '--prepare', str(dest)])
        context = dest / 'context'
        self.assertEqual({p.name for p in context.iterdir()}, {'Dockerfile', 'download_agy.py'})
        self.assertEqual((context / 'Dockerfile').read_bytes(), (coding.DATA / row['recipe']).read_bytes())
        self.assertEqual((context / 'download_agy.py').read_bytes(),
                         (coding.DATA / row['build_context']['download_agy.py']).read_bytes())
        self.assertEqual(json.loads((dest / 'build-args.json').read_bytes()), row['build_args'])
        for context in ({}, {'download_agy.py': 'recipes/modern/other.py'}, {'../download_agy.py': 'bad'}):
            with self.assertRaises(ValueError):
                coding.recipe(row | {'build_context': context})
        with self.assertRaises(ValueError):
            coding.recipe(row | {'build_args': {**row['build_args'], 'AGY_URL': 'https://other.invalid/script'}})
        self.run_docker.assert_not_called()

    def test_all_archived_rounds_prepare_offline_or_refuse_missing_evidence(self):
        for game in coding.GAMES:
            rows = json.loads((coding.DATA / 'records' / f'{game}.json').read_bytes())
            self.assertTrue(rows)
            for i, row in enumerate(rows):
                dest = self.tmp / game / str(i)
                args = [game, '--round', row['round_id'], '--prepare', str(dest)]
                with self.subTest(game=game, round_id=row['round_id']):
                    if not row.get('recipe') or not row.get('version') or not row.get('build_args'):
                        with self.assertRaises(SystemExit):
                            coding.main(args)
                        self.assertFalse(dest.exists())
                        continue
                    coding.main(args)
                    sources = {'Dockerfile': row['recipe'], **(row.get('build_context') or {})}
                    files = {f.name: f.read_bytes() for f in (dest / 'context').iterdir()}
                    self.assertEqual(files, {k: (coding.DATA / v).read_bytes() for k, v in sources.items()})
                    self.assertEqual(json.loads((dest / 'build-args.json').read_bytes()), row['build_args'])
        self.run_docker.assert_not_called()

    def test_build_failure_cleans_context_and_does_not_run_image(self):
        self.run_docker.side_effect = subprocess.CalledProcessError(1, ['docker', 'build'])
        with patch.object(coding, 'DATA', self.data), self.assertRaises(SystemExit) as exc:
            coding.main(['chain', '--round', 'cup1-astra', '--build'])
        self.assertNotEqual(exc.exception.code, 0)
        self.run_docker.assert_called_once()
        self.assertFalse(self.run_docker.call_args.kwargs['cwd'].exists())
        self.assertIn('构建失败', self.out.getvalue())
        self.assertNotIn('docker run', self.out.getvalue())
