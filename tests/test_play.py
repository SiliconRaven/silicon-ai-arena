"""Offline tests. No compiler, contestant or server is launched."""
from contextlib import ExitStack, redirect_stderr, redirect_stdout
from hashlib import sha256
from io import StringIO
import json
from pathlib import Path
import shutil
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch
import zipfile

from arena import package, play, public_match
from selftest import export_starters


class PlayTest(unittest.TestCase):
    def setUp(self):
        stack = ExitStack()
        self.addCleanup(stack.close)
        self.root = Path(stack.enter_context(tempfile.TemporaryDirectory())).resolve()
        self.out = StringIO()
        stack.enter_context(redirect_stdout(self.out))
        stack.enter_context(redirect_stderr(self.out))
        for name in ('public_match.play', 'escort_match.play', 'native_match.compiler'):
            stub = patch('arena.play.' + name, side_effect=AssertionError('unexpected execution'))
            setattr(self, name.split('.')[0], stack.enter_context(stub))

    def test_prepare_all_games(self):
        self.assertIn('arena/play.py', package.SHARED_FILES)
        for key in ('chain', 'dungeon', 'escort', 'knockback', 'smash', 'mech'):
            with self.subTest(game=key):
                folder = self.root / 'new folder' / key
                game = public_match.GAMES[key]
                with patch.dict(public_match.GAMES, {key: game}, clear=True):
                    play.main([key, '--prepare', str(folder)])
                files = {f.relative_to(folder).as_posix(): f.read_text(encoding='utf-8')
                         for f in folder.rglob('*') if f.is_file()}
                self.assertTrue({'README.md', 'RULES.md', 'rules.json', 'LICENSE', game.entry_file} <= files.keys())
                self.assertEqual((folder / 'LICENSE').read_bytes(), (play.ROOT / 'LICENSE').read_bytes())
                self.assertTrue(json.loads(files['rules.json']))
                text = '\n'.join(files.values())
                self.assertNotRegex(text, r'workspace/|submission/|baseline/|entrants/|arena\.public_match|'
                                          r'clock\.py|team_\w+\.py|开场白|交卷|限时|会议|邮件|复盘|Docker')
                self.assertNotIn(str(game.root), text)
                self.assertNotIn('PROMPT.md', files)
                if key == 'dungeon':
                    self.assertIn(json.loads(files['squad.json'])['avatar'], files)
                if key in ('knockback', 'smash', 'mech'):
                    self.assertIn('include/baseline_policy.hpp', files)
                    self.assertIn('include/step_worker.hpp', files)
                if key == 'mech':
                    self.assertIn('loadout.json', files)
                if key == 'chain':
                    self.assertTrue({'engine.hpp', 'json.hpp', 'maps.json'} <= files.keys())
                if key == 'escort':
                    self.assertIn('#include <native/bots/starter.hpp>', files['bot.cpp'])
                    self.assertNotIn('native/bots/policies.hpp', files)

    def test_published_and_exported_starters_match_prepare(self):
        output = self.root / 'export'
        export_starters.export(output)
        with self.assertRaises(FileExistsError):
            export_starters.export(output)
        self.assertEqual(len(list(output.glob('*/play.zip'))), 6)
        for key, game in public_match.GAMES.items():
            folder = self.root / f'my-{key}'
            play.prepare(game, folder)
            expected = {p.relative_to(self.root).as_posix(): p.read_bytes()
                        for p in folder.rglob('*') if p.is_file()}
            for path in (game.root / 'play.zip', output / key / 'play.zip'):
                with self.subTest(path=path), zipfile.ZipFile(path) as archive:
                    self.assertEqual(archive.namelist(), sorted(expected))
                    self.assertEqual(archive.comment, b'')
                    for entry in archive.infolist():
                        name = entry.filename
                        self.assertRegex(name, rf'^my-{key}/(?:LICENSE|(?:[a-z]+/)*[\w-]+\.(?:cpp|hpp|json|md|py))$')
                        self.assertEqual(entry.create_system, 3)
                        self.assertEqual(entry.external_attr, 0o100644 << 16)
                        self.assertEqual(entry.date_time, (2026, 1, 1, 0, 0, 0))
                        self.assertEqual(entry.extra + entry.comment, b'')
                        self.assertEqual(entry.compress_type, zipfile.ZIP_DEFLATED)
                        # Compare uncompressed content across Python and zlib versions.
                        data = archive.read(entry)
                        self.assertEqual(sha256(data).digest(), sha256(expected[name]).digest(), name)
                        self.assertEqual(data, expected[name], name)

    def test_prepare_ignores_local_files_and_user_program(self):
        source = self.root / 'source'
        game = public_match.GAMES['dungeon']
        for name in ('workspace/baseline/bot.py', 'workspace/baseline/squad.json',
                     'workspace/RULES.md', 'game/rules.json'):
            (source / name).parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(game.root / name, source / name)
        (source / 'workspace/my-bot').mkdir()
        for name in ('workspace/my-bot/bot.py', 'workspace/baseline/extra.py'):
            (source / name).write_bytes(b'local-only')
        target = self.root / 'prepared'
        play.prepare(SimpleNamespace(root=source, id='dungeon', title=game.title), target)
        self.assertNotIn('local-only', (target / 'bot.py').read_text(encoding='utf-8'))
        self.assertFalse((target / 'extra.py').exists())

    def test_never_overwrite_or_combine_modes(self):
        folder = self.root / 'mine'
        folder.mkdir()
        sentinel = folder / 'bot.cpp'
        sentinel.write_bytes(b'keep')
        for options in (['--prepare', folder], ['--prepare', sentinel],
                        ['--prepare', self.root / 'new', '--bot', folder], ['--bot', self.root / 'missing']):
            with self.assertRaises(SystemExit):
                play.main(['chain', *map(str, options)])
        self.assertEqual(sentinel.read_bytes(), b'keep')
        self.assertEqual(list(folder.iterdir()), [sentinel])
        self.assertFalse((self.root / 'new').exists())

    def test_missing_compiler(self):
        self.native_match.side_effect = SystemExit('missing compiler')
        with self.assertRaises(SystemExit):
            play.main(['chain'])
        self.assertIn('C++17', self.out.getvalue())

    def test_exactly_one_match_and_replay(self):
        self.native_match.side_effect = None
        self.native_match.return_value = sys.executable

        def fake_match(lineup, *, games, seed, game, on_match):
            self.assertEqual((games, seed), (1, 1))
            if game.id == 'escort':
                slots = lineup['slots']
                self.assertEqual([s['id'] for s in slots], ['self']*4 + ['tier1_weak']*4 + ['tier2_mid']*4)
                self.assertEqual(slots[0]['folder'], expected)
            else:
                self.assertEqual(lineup[0][1], expected)
                self.assertEqual([p if isinstance(p, str) else p.name for _, p in lineup[1:]], play.PLAYERS[game.id])
            on_match({'replay': replay})
            return {'output': 'test', 'totals': [{'name': '我', 'score': 1, 'kills': 0}]}

        self.public_match.side_effect = self.escort_match.side_effect = fake_match
        for key, game in public_match.GAMES.items():
            folder = self.root / key
            play.prepare(game, folder)
            is_3d = key in ('chain', 'mech', 'escort')
            replay = '/viewer.html?src=/output/test/0001.json' if is_3d else '/output/test/0001.html'
            for expected, options in ((game.root / 'workspace/baseline', []), (folder, ['--bot', str(folder)])):
                with self.subTest(game=key, options=options):
                    self.native_match.reset_mock()
                    self.public_match.reset_mock()
                    self.escort_match.reset_mock()
                    output = StringIO()
                    with redirect_stdout(output):
                        play.main([key, *options])
                    self.assertEqual(self.public_match.call_count + self.escort_match.call_count, 1)
                    self.assertEqual(self.native_match.called, key != 'dungeon')
                    self.assertIn('http://127.0.0.1:8786' + replay if is_3d else '0001.html', output.getvalue())
