"""Offline tests for the team season of Element Arena. Never compile or start an entrant."""
import gzip
import hashlib
from http.server import ThreadingHTTPServer
import io
import json
from pathlib import Path
import tempfile
import threading
import unittest
from unittest.mock import patch
from urllib.request import urlopen
import zipfile

from arena import ROOT, element_match, element_teams, package, public_match, tournament
from arena.element_signals import codebook, translate_signals
import server

GAME = public_match.GAMES['element-teams']
LEDGER = ROOT / 'results/ledgers/element-teams'
ROSTER = json.loads((GAME.root / 'entrants/roster.json').read_bytes())
FIELDS = {field['id']: field for field in element_teams.maps(GAME.root)}


def finished(places, kills):
    """The part of a match document that decides the scores."""
    ranks = [places.index(p+1) for p in range(len(places))]
    return {'META': {'rules': {**GAME.rules, 'teams': {**GAME.rules['teams'], 'count': len(places), 'size': 3}}},
            'EVNT': [{'type': 'match_end', 'kills': kills}], 'RSLT': {'ranks': ranks}}


class ElementTeamsTest(unittest.TestCase):
    def test_roster_matches_the_published_files_and_results(self):
        board = json.loads((LEDGER / 'standings.json').read_bytes())
        self.assertEqual([(t['id'], t['name'], [m['name'] for m in t['members']]) for t in board['teams']],
                         [(t['id'], t['name'], [m['name'] for m in t['members']]) for t in ROSTER])
        # The two versions of a squad never share a folder.
        self.assertEqual({t['id']: t['folder'] for t in ROSTER},
                         {'red': 'league/red', 'blue': 'league/blue', 'yellow': 'league/yellow', 'green': 'league/green',
                          'yellow-final': 'final/yellow', 'green-final': 'final/green'})
        listed = {'roster.json'}
        for team in ROSTER:
            for member in team['members']:
                name = f"{team['folder']}/{member['id']}/bot.cpp"
                listed.add(name)
                source = (GAME.root / 'entrants' / name).read_bytes()
                self.assertEqual(hashlib.sha256(source).hexdigest(), member['source_sha256'], name)
            if 'formation_sha256' in team:
                name = f"{team['folder']}/formation.json"
                listed.add(name)
                value = json.loads((GAME.root / 'entrants' / name).read_bytes())
                text = json.dumps(value, ensure_ascii=False, sort_keys=True, separators=(',', ':'))
                self.assertEqual(hashlib.sha256(text.encode()).hexdigest(), team['formation_sha256'], name)
        self.assertEqual({p.relative_to(GAME.root / 'entrants').as_posix()
                          for p in (GAME.root / 'entrants').rglob('*') if p.is_file()}, listed)

    def test_scores_equal_the_official_ledger(self):
        seen = set()
        for stage in ('league', 'final'):
            with gzip.open(LEDGER / f'{stage}.jsonl.gz', 'rt', encoding='utf-8') as lines:
                for row in map(json.loads, lines):
                    seen.add((stage, len(row['teams'])))
                    self.assertEqual(element_teams.tally(finished(row['places'], row['knockouts'])),
                                     {'scores': row['scores'], 'kills': row['knockouts'], 'ranks': row['places']})
        self.assertEqual(seen, {('league', 2), ('league', 4), ('final', 2)})

    def test_sides(self):
        team = element_teams.resolve(GAME, 'yellow')
        self.assertEqual((team.name, team.members, team.color), ('黄队', ['Sol', 'Step', 'Opus'], 2))
        self.assertTrue(team.formation)
        self.assertEqual(element_teams.resolve(GAME, 'sol, step ,opus'), team)  # Bare names mean the league version.
        final = element_teams.resolve(GAME, 'yellow-final')
        self.assertEqual((final.name, final.members, final.color), ('黄队决赛版', team.members, team.color))
        self.assertNotEqual(final.seats, team.seats)
        self.assertIsNone(element_teams.resolve(GAME, 'yellow-final/sol,yellow/step,yellow-final/opus').formation)
        self.assertEqual(element_teams.resolve(GAME, ['yellow/sol', 'yellow/step', 'yellow/opus']), team)
        self.assertIsNone(element_teams.resolve(GAME, 'step,sol,opus').formation)
        self.assertIsNone(element_teams.resolve(GAME, 'red').formation)
        mixed = element_teams.resolve(GAME, 'sage,astra,self', name='混编')
        self.assertEqual((mixed.name, mixed.members, mixed.formation), ('混编', ['元素大师', 'Astra', '我的程序'], None))
        self.assertEqual(element_teams.resolve(GAME, 'pyro').members, ['纵火犯'] * 3)
        for bad in ('', 'sol,step', 'nobody', 'sol,step,opus,sage', 5, ['sol', 1, 2]):
            with self.subTest(side=bad), self.assertRaises(ValueError):
                element_teams.resolve(GAME, bad)
        self.assertEqual([name for name, _ in element_teams.lineup(GAME, ['sage', 'sage'])], ['元素大师队', '元素大师队 2'])
        for sides in (['yellow'], ['yellow'] * 5, 'yellow'):
            with self.subTest(sides=sides), self.assertRaises(ValueError):
                element_teams.lineup(GAME, sides)

    def test_own_folder(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp).resolve()
            for name in ('bot.cpp', 'bot3.cpp'):
                (folder / name).write_text('// bot', encoding='utf-8')
            (folder / 'formation.json').write_text('{"meadow":{"3v3":{"default":[[1,3],[3,3],[3,1]]}}}', encoding='utf-8')
            team = element_teams.resolve(GAME, 'self', bot=str(folder))
            self.assertEqual([seat.program.name for seat in team.seats], ['bot.cpp', 'bot.cpp', 'bot3.cpp'])
            self.assertTrue(team.formation)
            self.assertIsNone(element_teams.resolve(GAME, 'self,self,sage', bot=str(folder)).formation)
            (folder / 'formation.json').write_text('{"meadow":{"3v3":{"default":[[9,9],[3,3],[3,1]]}}}', encoding='utf-8')
            with self.assertRaisesRegex(ValueError, '阵型文件有误'):
                element_teams.resolve(GAME, 'self', bot=str(folder))

    def test_corners_formations_colours_and_labels(self):
        def meta(sides, order=None, field='meadow'):
            lineup = element_teams.lineup(GAME, sides)
            return element_teams.describe([t for _, t in lineup], [n for n, _ in lineup], GAME.rules, FIELDS[field], 1, order)
        duel = meta(['yellow', 'red'], [0, 1])
        default = json.loads((GAME.root / 'entrants/league/yellow/formation.json').read_bytes())['meadow']['3v3']['default']
        self.assertEqual(duel['rules']['deployment'], {'order': [0, 1], 'cells': [default, None]})
        self.assertEqual([s['formationApplied'] for s in duel['seats']], [True] * 3 + [False] * 3)
        turned = meta(['yellow', 'red'], [1, 0])['rules']['deployment']['cells'][0]
        self.assertEqual(turned, [[22 - x, 22 - y] for x, y in default])
        four = meta(['red', 'blue', 'yellow', 'green'])
        self.assertEqual(sorted(four['rules']['deployment']['order']), [0, 1, 2, 3])
        self.assertEqual([s['teamColor'] for s in four['seats'][::3]], [0, 1, 2, 3])
        self.assertEqual((four['rules']['teams']['count'], four['rules']['teams']['size']), (4, 3))
        self.assertNotIn('deployment', meta(['red', 'blue', 'yellow'])['rules'])
        same = meta(['yellow', 'yellow'])
        self.assertEqual([s['label'] for s in same['seats'][::3]], ['Sol 1-1', 'Sol 2-1'])
        self.assertEqual(len({s['teamColor'] for s in same['seats']}), 2)

    def test_signal_captions(self):
        book = codebook('// @element-signal {"word":7,"text":"集火"}\n// @element-team-signal {"word":9,"text":"撤退"}\n'.encode())
        doc = {'META': {'seats': [dict(seat=i, team=i // 3, label=str(i)) for i in range(6)],
                        'rules': {'teams': {'count': 2, 'size': 3}}},
               'EVNT': [dict(type='team_signal', seat=0, team=0, slot=0, signal=w, word=w, value=w) for w in (7, 9, 8)]}
        translate_signals(doc, {0: book})
        self.assertEqual([e.get('text') for e in doc['EVNT']], ['集火', '撤退', None])
        spoken = [m['id'] for t in ROSTER for m in t['members']
                  if codebook((GAME.root / 'entrants' / t['folder'] / m['id'] / 'bot.cpp').read_bytes())]
        self.assertLessEqual({'sol', 'step', 'opus', 'astra', 'qwen', 'neon', 'deepseek'}, set(spoken))

    def test_tournament_of_sides(self):
        pool, custom = tournament._resolve_element_teams(GAME, None, None, None)
        self.assertEqual(([row['id'] for row in pool], custom), (['red', 'blue', 'yellow', 'green'], set()))
        for group, ids in {'final': ['yellow-final', 'green-final'], 'all': [row['id'] for row in ROSTER]}.items():
            pool, _ = tournament._resolve_element_teams(GAME, [group], None, None)
            self.assertEqual([row['id'] for row in pool], ids)
        self.assertEqual(len({row['name'] for row in pool}), len(ROSTER))
        pool, custom = tournament._resolve_element_teams(
            GAME, ['yellow', 'practice'], [str(GAME.root / 'workspace/baseline')], ['混编=self,sol,sage'])
        self.assertEqual([row['id'] for row in pool][:5], ['yellow', 'starter', 'pyro', 'storm', 'sage'])
        self.assertEqual(len(custom), 2)
        self.assertEqual(tournament._parse_player_counts(None, GAME, 4), [4])
        with self.assertRaises(ValueError):
            tournament._parse_player_counts('5', GAME, 6)
        schedule = tournament._schedule_ffa(GAME, pool, custom, [2], 1, None, 1, 'all', True)
        self.assertEqual(len(schedule['matches']), 11)
        self.assertTrue(all(custom & set(match['seats']) for match in schedule['matches']))

    def test_workspace_zip_is_complete_and_neutral(self):
        with zipfile.ZipFile(GAME.root / 'workspace.zip') as archive:
            files = {i.filename: archive.read(i) for i in archive.infolist()}
        for listing in ('SHA256.txt', 'workspace/SHA256.txt'):
            base = listing[:-len('SHA256.txt')]
            for line in files[listing].decode().splitlines():
                digest, name = line.split(maxsplit=1)
                with self.subTest(listing=listing, name=name):
                    self.assertEqual(hashlib.sha256(files[base + name]).hexdigest(), digest)
        same = {f'native/include/{name}.hpp': f'native/include/{name}.hpp' for name in ('engine', 'json', 'player')}
        same |= {'RULES.md': 'workspace/RULES.md', 'bot.cpp': 'workspace/baseline/bot.cpp',
                 'formation.json': 'workspace/baseline/formation.json', 'game/rules.json': 'rules.json',
                 'game/maps.json': 'game/maps.json', 'game/modes.json': 'game/modes.json'}
        for name, path in same.items():
            with self.subTest(name=name):
                self.assertEqual(files['workspace/' + name], (GAME.root / path).read_bytes())
        self.assertEqual(files['workspace/formation.py'], (ROOT / 'arena/element_formation.py').read_bytes())
        self.assertFalse([name for name in files if 'previous' in name])
        names = [m['short'] for t in ROSTER for m in t['members'] if m['short'] != 'Step'] + [t['name'] for t in ROSTER]
        for name in ('workspace/BRIEF.md', 'workspace/PROMPT.md', 'workspace/README.md', 'README.md'):
            text = files[name].decode()
            self.assertFalse([word for word in names if word in text], name)
        self.assertIn('本地选手，你有 80 分钟', files['workspace/PROMPT.md'].decode())

    def test_final_workspace_adds_only_what_the_finalists_got(self):
        league, final = ({i.filename: archive.read(i) for i in archive.infolist()} for archive in
                         map(zipfile.ZipFile, (GAME.root / 'workspace.zip', GAME.root / 'workspace-final.zip')))
        for listing in ('SHA256.txt', 'workspace/SHA256.txt'):
            base = listing[:-len('SHA256.txt')]
            for digest, name in (line.split(maxsplit=1) for line in final[listing].decode().splitlines()):
                self.assertEqual(hashlib.sha256(final[base + name]).hexdigest(), digest, name)
        self.assertEqual(set(final) - set(league),
                         {'workspace/NEXT_ROUND.md', *(f'workspace/inputs/{n}' for n in ('REPORT.md', 'matches.csv', 'standings.json'))})
        self.assertEqual({name for name in league if final[name] != league[name]},
                         {'README.md', 'SHA256.txt', *(f'workspace/{n}' for n in (
                             'PROMPT.md', 'SHA256.txt', 'practice_experiment.py', 'team_tools.py'))})
        self.assertEqual(final['workspace/PROMPT.md'], final['workspace/NEXT_ROUND.md'])
        self.assertTrue(final['workspace/NEXT_ROUND.md'].decode().startswith('本地选手，循环赛打完了'))

    def test_packages(self):
        player, audience = package.contents(GAME), package.contents(GAME, with_entrants=True)
        base = 'games/ai-element-teams/'
        for files in (player, audience):
            for name in ('arena/element_teams.py', 'arena/element_formation.py', 'arena/element_signals.py',
                         base + 'workspace.zip', base + 'rules.json', base + 'game/modes.json',
                         base + 'workspace/my-bot/formation.json', base + 'replay/viewer.html', base + 'assets/CREDITS.md',
                         'games/ai-element/replay/sfx/CREDITS.md', 'games/ai-element/replay/sfx/ko_1.mp3',
                         'games/ai-chain/replay/three/three.module.min.js', 'games/ai-chain/replay/three/LICENSE'):
                self.assertIn(name, files)
            self.assertFalse([name for name in files if name.endswith(('.glb', '.png', '.jpg', '.webp'))])
        entrants = {name for name in audience if name.startswith(base + 'entrants/')}
        self.assertEqual(len([name for name in entrants if name.endswith('/bot.cpp')]), 3 * len(ROSTER))
        self.assertLessEqual({base + 'entrants/league/yellow/formation.json', base + 'entrants/final/yellow/formation.json'}, entrants)
        self.assertEqual([base + 'workspace-final.zip' in files for files in (player, audience)], [False, True])
        self.assertEqual([name for name in player if name.startswith(base + 'entrants/')], [base + 'entrants/roster.json'])
        self.assertEqual(player[base + 'entrants/roster.json'], b'[]\n')
        with zipfile.ZipFile(io.BytesIO(package.bundle(GAME, with_entrants=True))) as archive:
            self.assertTrue(all(name.startswith('ai-arena-element-teams/') for name in archive.namelist()))

    def test_console_serves_the_viewer_and_its_shared_files(self):
        quiet = patch.object(server.Handler, 'log_message')
        quiet.start()
        self.addCleanup(quiet.stop)
        web = ThreadingHTTPServer(('127.0.0.1', 0), server.Handler)
        self.addCleanup(web.server_close)
        self.addCleanup(web.shutdown)
        threading.Thread(target=web.serve_forever, daemon=True).start()
        base = f'http://127.0.0.1:{web.server_port}/'
        for name, path in {
            'viewer.html': GAME.root / 'replay/viewer.html', 'skills.html': GAME.root / 'replay/skills.html',
            'sfx/ko_1.mp3': public_match.ELEMENT.root / 'replay/sfx/ko_1.mp3', 'rules.json': GAME.root / 'rules.json',
            'maps.json': GAME.root / 'game/maps.json',
            'three/three.module.min.js': public_match.CHAIN.root / 'replay/three/three.module.min.js',
        }.items():
            with self.subTest(name=name), urlopen(base + 'element-teams-replay/' + name) as response:
                self.assertEqual(response.read(), path.read_bytes())
        with urlopen(base + 'api/games') as response:
            shown = next(game for game in json.load(response) if game['id'] == GAME.id)
        self.assertEqual((shown['mode'], shown['default_teams']), ('team_element', ['yellow-final', 'green-final']))


if __name__ == '__main__':
    unittest.main()
