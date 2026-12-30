"""Offline tests for arena.play. No compiler, contestant or server is launched."""
from contextlib import ExitStack, redirect_stderr, redirect_stdout
from io import StringIO
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

from arena import package, play, public_match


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

    def test_prepare_extracts_official_workspace_for_all_games(self):
        self.assertIn('arena/play.py', package.SHARED_FILES)
        for key in ('chain', 'dungeon', 'escort', 'knockback', 'smash', 'mech', 'element', 'element-teams', 'siege'):
            with self.subTest(game=key):
                folder = self.root / 'new folder' / key
                game = public_match.GAMES[key]
                self.assertFalse((game.root / 'play.zip').exists())
                output = StringIO()
                with patch.dict(public_match.GAMES, {key: game}, clear=True), redirect_stdout(output):
                    play.main([key, '--prepare', str(folder)])
                agent_rel, submit_rel = play.WORKSPACE_LAYOUT[key]
                self.assertTrue((folder / agent_rel).is_dir())
                self.assertIn(str((folder / agent_rel).absolute()), output.getvalue())
                self.assertIn(str(folder / submit_rel), output.getvalue())
                with zipfile.ZipFile(game.root / 'workspace.zip') as archive:
                    expected_files = {info.filename for info in archive.infolist() if not info.is_dir()}
                extracted_files = {p.relative_to(folder).as_posix() for p in folder.rglob('*') if p.is_file()}
                self.assertEqual(extracted_files, expected_files)
                if key == 'mech':
                    self.assertTrue((folder / 'workspace/round-1/starter/RULES.md').is_file())
                    self.assertTrue((folder / 'workspace/round-1/starter/baseline/bot.cpp').is_file())
                else:
                    self.assertTrue((folder / 'workspace/PROMPT.md').is_file())
                    self.assertTrue((folder / 'workspace/RULES.md').is_file())

    def test_safe_extract_rejects_traversal_and_symlinks(self):
        bad_traversal = self.root / 'bad-traversal.zip'
        with zipfile.ZipFile(bad_traversal, 'w') as archive:
            archive.writestr('../escape.txt', 'nope')
        with self.assertRaises(ValueError):
            play.safe_extract(bad_traversal, self.root / 'out1')
        self.assertFalse((self.root / 'out1').exists())

        bad_symlink = self.root / 'bad-symlink.zip'
        with zipfile.ZipFile(bad_symlink, 'w') as archive:
            info = zipfile.ZipInfo('workspace/link')
            info.external_attr = (0o120777 << 16)
            archive.writestr(info, '/etc/passwd')
        with self.assertRaises(ValueError):
            play.safe_extract(bad_symlink, self.root / 'out2')
        self.assertFalse((self.root / 'out2').exists())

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

    def test_bot_hint_when_pointing_to_parent_workspace(self):
        folder = self.root / 'chain-prep'
        sub = folder / 'workspace/submission'
        sub.mkdir(parents=True)
        (sub / 'bot.cpp').write_text('// ok', encoding='utf-8')
        output = StringIO()
        with redirect_stderr(output), self.assertRaises(SystemExit):
            play.main(['chain', '--bot', str(folder)])
        self.assertIn(str(sub), output.getvalue())

        mech_ws = self.root / 'mech-prep' / 'workspace'
        mech_sub = mech_ws / 'round-1/starter/submission'
        mech_sub.mkdir(parents=True)
        (mech_sub / 'bot.cpp').write_text('// ok', encoding='utf-8')
        output = StringIO()
        with redirect_stderr(output), self.assertRaises(SystemExit):
            play.main(['mech', '--bot', str(mech_ws)])
        self.assertIn(str(mech_sub), output.getvalue())

    def test_missing_compiler(self):
        self.native_match.side_effect = SystemExit('missing compiler')
        with self.assertRaises(SystemExit):
            play.main(['chain'])
        self.assertIn('C++17', self.out.getvalue())

    def test_exactly_one_match_and_replay(self):
        self.native_match.side_effect = None
        self.native_match.return_value = sys.executable

        def fake_match(lineup, *, games, seed, game, on_match):
            self.assertEqual((games, seed), (2 if game.id == 'siege' else 1, 1))
            if game.id == 'escort':
                slots = lineup['slots']
                self.assertEqual([s['id'] for s in slots], ['self']*4 + ['tier1_weak']*4 + ['tier2_mid']*4)
                self.assertEqual(slots[0]['folder'], expected)
            elif game.id == 'element-teams':
                self.assertEqual([name for name, _ in lineup], ['我的队伍', '纵火犯队'])
                self.assertEqual({seat.program for seat in lineup[0][1].seats}, {expected.resolve() / 'bot.cpp'})
            else:
                self.assertEqual(lineup[0][1], expected)
                self.assertEqual([p if isinstance(p, str) else p.name for _, p in lineup[1:]], play.PLAYERS[game.id])
            on_match({'replay': replay, 'map_name': '图', 'defender': '我', 'attacker': '它', 'defense': 60, 'attack': 40,
                      'outcome': '', 'notes': [], 'faults': []})
            return {'output': 'test', 'totals': [{'name': '我', 'score': 1, 'kills': 0, 'attack': 1, 'defense': 1}]}

        self.public_match.side_effect = self.escort_match.side_effect = fake_match
        for key, game in public_match.GAMES.items():
            bot_dir = self.root / f'bot-{key}'
            bot_dir.mkdir()
            (bot_dir / game.entry_file).write_text('{}' if key == 'dungeon' else '// bot', encoding='utf-8')
            is_3d = key in ('chain', 'mech', 'escort', 'element', 'element-teams', 'siege')
            replay = '/viewer.html?src=/output/test/0001.json' if is_3d else '/output/test/0001.html'
            for expected, options in ((game.root / 'workspace/baseline', []), (bot_dir, ['--bot', str(bot_dir)])):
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
