"""Offline tests for AI Siege. Never compile or start an entrant."""
import asyncio
import ctypes
import hashlib
from http.server import ThreadingHTTPServer
import io
import json
import os
from pathlib import Path
import sys
import tempfile
import threading
import time
import unittest
from unittest.mock import patch
from urllib.error import HTTPError
from urllib.request import urlopen
import zipfile

from arena import ROOT, package, public_match, siege_match, siege_runner, tournament
import server

GAME = public_match.GAMES['siege']
MAPS = ('outpost', 'fork', 'summits')

# Seat 1 of these scripted matches answers one battle turn with a line that is not JSON.
REFEREE = '''import json, sys
for line in sys.stdin:
    msg = json.loads(line)
    if msg['t'] == 'init':
        out = {'done': False, 'obsBySeat': {'0': {}, '1': {}}, 'defaultAction': {}, 'frame': {'tick': 0}, 'events': []}
    elif msg['t'] == 'step':
        end = msg['turn'] == 3
        out = {'done': end, 'actionTick': msg['turn'], 'effectiveActions': msg['actions'], 'frame': {'tick': msg['turn']},
               'events': []}
        out |= {'result': {'winner': None}} if end else {'obsBySeat': {'0': {}, '1': {}}}
    else:
        break
    print(json.dumps(out), flush=True)
'''
SEAT = '''import json, sys
for line in sys.stdin:
    msg = json.loads(line)
    if msg['t'] == 'end':
        break
    if msg['t'] == 'init':
        print(json.dumps({'t': 'ready', 'proto': msg['proto']}), flush=True)
    elif sys.argv[1] == 'bad' and msg['turn'] == 2:
        print('oops', flush=True)
    else:
        print(json.dumps({'t': 'act', 'proto': msg['proto'], 'turn': msg['turn'], 'act': {'turn': msg['turn']}}), flush=True)
'''


def alive(pid):
    if os.name == 'nt':
        kernel = ctypes.WinDLL('kernel32')
        kernel.OpenProcess.restype = ctypes.c_void_p
        handle = ctypes.c_void_p(kernel.OpenProcess(0x100000, False, pid))  # SYNCHRONIZE
        if not handle.value:
            return False
        running = kernel.WaitForSingleObject(handle, 0) != 0
        kernel.CloseHandle(handle)
        return running
    try:
        return Path(f'/proc/{pid}/stat').read_text().rsplit(')', 1)[1].split()[0] != 'Z'
    except FileNotFoundError:
        return False


def finished(attack, core=0, breach=-1):
    end = {'type': 'match_end', 'attackScore': attack, 'defenseScore': 100 - attack, 'coreHp': core, 'coreMaxHp': 8400,
           'breachTick': breach, 'missed': [0, 0]}
    return {'META': {'notes': []}, 'FRAM': [{'tickRate': 30}], 'EVNT': [end]}


class SiegeTest(unittest.TestCase):
    def folder(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        return Path(temp.name)

    def test_scores_and_exact_means(self):
        self.assertEqual(siege_match.tally(finished(40.25, core=2100))['scores'], [59.75, 40.25])
        self.assertEqual(siege_match.tally(finished(40.25, core=2100))['outcome'], '主堡守住，剩 2100/8400 血')
        self.assertEqual(siege_match.tally(finished(90, breach=1350))['outcome'], '45.0 秒打穿主堡')
        self.assertEqual(siege_match.standing([], []), {'score': 0, 'attack': None, 'defense': None})
        self.assertEqual(siege_match.standing([], [80.5])['score'], 80.5)
        # 0.005 is a tie and goes to the even digit. Floats would put 50.005 above or below it.
        self.assertEqual(siege_match.standing([50.01], [50.0]), {'score': 50.0, 'attack': 50.01, 'defense': 50.0})
        self.assertEqual(siege_match.standing([50.03], [50.0])['score'], 50.02)

    def test_plans_are_found_replaced_and_checked(self):
        folder = self.folder()
        (folder / 'deploys/fork').mkdir(parents=True)
        (folder / 'bases').mkdir()
        me = siege_match.Side('我', 'mine', 'x', folder=folder)
        rival, other = siege_match.Side('甲', 'alpha', 'x'), siege_match.Side('乙', 'beta', 'x')
        baseline = GAME.root / 'workspace/baseline'

        def find(role, map_id='fork', opponent=rival):
            return siege_match.find_plan(GAME.root, me, role, map_id, opponent)

        path, note = find('attack')
        self.assertEqual(path, (baseline / 'deploys/fork.json').resolve())
        self.assertIn('用起步方案补上', note)
        (folder / 'deploys/fork/beta.json').write_text('{}', encoding='utf-8')
        path, note = find('attack')
        self.assertEqual(path.name, 'beta.json')
        self.assertIn('没有针对甲的派兵方案', note)
        self.assertEqual(find('attack', opponent=other)[1], '')
        (folder / 'deploys/fork.json').write_text('{}', encoding='utf-8')
        self.assertEqual((find('attack')[0].name, find('attack')[1]), ('fork.json', ''))
        path, note = find('defense')
        self.assertEqual(path, (baseline / 'bases/fork.json').resolve())
        self.assertIn('缺少基地方案 bases/fork.json', note)
        for bad in ('{', '[]'):
            (folder / 'bases/fork.json').write_text(bad, encoding='utf-8')
            with self.subTest(bad=bad), self.assertRaisesRegex(ValueError, r'fork\.json'):
                find('defense')

    def test_only_program_sources_are_compiled(self):
        folder = self.folder()
        with self.assertRaisesRegex(ValueError, 'bot.cpp'):
            siege_match.sources(folder)
        for name in ('bot.cpp', 'aim.cpp', 'aim.hpp', 'include/deep/x.hpp', 'old/bot.cpp', 'bases/fork.json'):
            (folder / name).parent.mkdir(parents=True, exist_ok=True)
            (folder / name).write_text('//' + name, encoding='utf-8')
        self.assertEqual(set(siege_match.sources(folder)), {'bot.cpp', 'aim.cpp', 'aim.hpp', 'include/deep/x.hpp'})

    def test_runner_records_a_match_and_a_bad_answer(self):
        folder = self.folder()
        (folder / 'referee.py').write_text(REFEREE, encoding='utf-8')
        (folder / 'seat.py').write_text(SEAT, encoding='utf-8')
        seat = [sys.executable, str(folder / 'seat.py')]
        seats = [{'seat': 0, 'team': 0}, {'seat': 1, 'team': 1}]
      
        start = siege_runner.process

        def scripted(command, *args, **options):
            return start([sys.executable, *command] if command[0].endswith('referee.py') else command, *args, **options)

        with patch.object(siege_runner, 'process', scripted):
            doc = asyncio.run(siege_runner.run_match(str(folder / 'referee.py'), [seat + ['ok'], seat + ['bad']],
                                                     seats=seats, rules=GAME.rules, seed=1))
        self.assertEqual([f['tick'] for f in doc['FRAM']], [0, 0, 1, 2, 3])
        self.assertEqual([(f['seat'], f['turn']) for f in doc['RSLT']['faults']], [(1, 2)])
        self.assertEqual(doc['META']['rulesSha256'], siege_runner.digest(GAME.rules))

    def test_nothing_a_side_started_outlives_the_match(self):
        folder = self.folder()
        (folder / 'child.py').write_text('import time\ntime.sleep(600)\n', encoding='utf-8')
        (folder / 'host.py').write_text('import subprocess, sys, time\n'
                                        'child = subprocess.Popen([sys.executable, sys.argv[1]])\n'
                                        'print(child.pid, flush=True)\ntime.sleep(600)\n', encoding='utf-8')

        async def leave():
            with patch.object(siege_runner, 'END_SECONDS', 0.1):
                async with siege_runner.process([sys.executable, str(folder / 'host.py'), str(folder / 'child.py')], 2**16) as host:
                    return int(await host.stdout.readline())

        child = asyncio.run(leave())
        for _ in range(50):
            if not alive(child):
                break
            time.sleep(0.1)
        self.assertFalse(alive(child))

    def test_every_pair_swaps_sides_on_every_map(self):
        pool, _ = tournament._resolve_ffa_pool(GAME, ['practice'], None)
        schedule = tournament._schedule_siege(GAME, pool, set(), None, None, 1, 'all', False)
        halves = [(m['map'], *m['seats']) for m in schedule['matches']]
        self.assertEqual((len(halves), len(set(halves))), (36, 36))
        for first, second in zip(halves[::2], halves[1::2]):
            self.assertEqual(second, (first[0], first[2], first[1]))
        self.assertEqual([m['seed'] for m in schedule['matches']], list(range(1, 37)))
        self.assertEqual(len(tournament._schedule_siege(GAME, pool, {'marshal'}, 2, None, 1, 'fork', True)['matches']), 12)
        with self.assertRaisesRegex(ValueError, '偶数'):
            tournament._schedule_siege(GAME, pool, set(), None, 3, 1, 'all', False)

        # The defender of every half takes 70 except the marshal, who also attacks better.
        records = {}
        for match in schedule['matches']:
            attack = 60 if match['seats'][1] == 'marshal' else 30
            records[match['index']] = {'status': 'ok', 'seats': match['seats'], 'scores': [100 - attack, attack], 'faults': [0, 1]}
        board = tournament._aggregate(schedule, records)
        rows = {row['id']: row for row in board['leaderboard']}
        self.assertEqual((rows['marshal']['rank'], rows['marshal']['avg_score']), (1, 65.0))
        self.assertEqual({(rows[i]['rank'], rows[i]['avg_score']) for i in ('starter', 'skyhammer', 'bulwark')}, {(2, 45.0)})
        self.assertEqual(rows['marshal']['faults'], 9)
        self.assertIn('| 1 | 元帅 | 18 | 65.00 | 60.00 | 70.00 | 9 |', tournament._render_markdown(board))

    def test_workspace_zip_is_complete_and_matches_the_game(self):
        with zipfile.ZipFile(GAME.root / 'workspace.zip') as archive:
            files = {i.filename: archive.read(i) for i in archive.infolist()}
        for listing, skipped in (('SHA256.txt', set()), ('workspace/SHA256.txt', {'SHA256.txt', 'PACKAGE.json'})):
            base = listing[:-len('SHA256.txt')]
            listed = {}
            for line in files[listing].decode().splitlines():
                digest, name = line.split('  ', 1)
                listed[name] = digest
                self.assertEqual(hashlib.sha256(files[base + name]).hexdigest(), digest, name)
            there = {name[len(base):] for name in files if name.startswith(base)}
            self.assertEqual(there - set(listed), skipped or {'SHA256.txt'})
        self.assertFalse([name for name in files if 'vendor/' in name or name.endswith(('.pyc', '.exe'))])
        same = {'RULES.md': 'workspace/RULES.md', 'starter/bot.cpp': 'workspace/baseline/bot.cpp',
                'game/rules.json': 'rules.json', 'game/maps.json': 'game/maps.json',
                'arena/siege_runner.py': ROOT / 'arena/siege_runner.py'}
        same |= {f'examples/{kind}/{m}.json': f'workspace/baseline/{kind}/{m}.json' for kind in ('bases', 'deploys') for m in MAPS}
        self.assertEqual(files['workspace/PROMPT.md'], files['workspace/prompts/coding.md'])
        same |= {name: name for name in ('native/referee.cpp', 'native/unit_host.cpp')}
        same |= {f'native/include/{name}.hpp': f'native/include/{name}.hpp' for name in ('engine', 'json', 'team_memory', 'trig')}
        for name, path in same.items():
            with self.subTest(name=name):
                self.assertEqual(files['workspace/' + name], (GAME.root / path).read_bytes())

    def test_contestants_are_the_sealed_hand_ins(self):
        roster = GAME.competitors()
        ids = [row['id'] for row in roster]
        self.assertEqual((len(ids), ids[:2]), (10, ['astra', 'opus']))
        for row in roster:
            folder = GAME.root / 'entrants' / row['id']
            with self.subTest(player=row['id']):
                there = {p.relative_to(folder).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
                         for p in folder.rglob('*') if p.is_file()}
                self.assertEqual(there, row['files'])
                self.assertEqual(row['source_sha256'], there['bot.cpp'])
                rivals = [i for i in ids if i != row['id']]
                self.assertEqual(sorted(row['rivals'].values()), sorted(rivals))
                self.assertEqual({n for n in there if n.startswith('deploys/')},
                                 {f'deploys/{m}/{rival}.json' for m in MAPS for rival in rivals})
                self.assertEqual(json.loads((folder / 'forecast.json').read_bytes()).keys(), row['rivals'].keys())
                # Against each other they play the plan written for that opponent. Nothing is borrowed.
                me = siege_match.Side(row['name'], row['id'], 'bot', folder=folder)
                for role, sides in (('defense', rivals[:1]), ('attack', rivals)):
                    for rival in sides:
                        for m in MAPS:
                            path, note = siege_match.find_plan(GAME.root, me, role, m, siege_match.Side(rival, rival, 'bot'))
                            self.assertEqual((note, folder in path.parents), ('', True))

        pool, _ = tournament._resolve_ffa_pool(GAME, None, None)
        self.assertEqual(len(tournament._schedule_siege(GAME, pool, set(), None, None, 1, 'all', False)['matches']), 270)

    def test_packages(self):
        files = package.contents(GAME)
        base = 'games/ai-siege/'
        for name in ('arena/siege_match.py', 'arena/siege_runner.py', base + 'workspace.zip', base + 'rules.json',
                     base + 'native/unit_host.cpp', base + 'native/include/engine.hpp', base + 'replay/viewer.html',
                     base + 'replay/styles/archipelago.js', base + 'replay/vendor/LICENSE', base + 'assets/CREDITS.md',
                     base + 'workspace/my-bot/bases/fork.json', base + 'workspace/baseline/deploys/fork.json',
                     'games/ai-chain/replay/three/three.module.min.js', 'games/ai-chain/replay/three/LICENSE'):
            self.assertIn(name, files)
        self.assertFalse([name for name in files if name.endswith(('.glb', '.png', '.jpg', '.webp'))])
        self.assertFalse([name for name in files if '/entrants/' in name and name.endswith('.cpp')])
        with zipfile.ZipFile(io.BytesIO(package.bundle(GAME))) as archive:
            self.assertTrue(all(name.startswith('ai-arena-player/') for name in archive.namelist()))
        audience = package.contents(GAME, with_entrants=True)
        entrants = {name for name in audience if name.startswith(base + 'entrants/')}
        self.assertEqual(entrants, {base + 'entrants/roster.json'} |
                         {f"{base}entrants/{row['id']}/{name}" for row in GAME.competitors() for name in row['files']})
        self.assertEqual(audience['README.md'], (GAME.root / 'AUDIENCE.md').read_bytes())

    def test_console_serves_the_viewer_and_its_samples(self):
        quiet = patch.object(server.Handler, 'log_message')
        quiet.start()
        self.addCleanup(quiet.stop)
        web = ThreadingHTTPServer(('127.0.0.1', 0), server.Handler)
        self.addCleanup(web.server_close)
        self.addCleanup(web.shutdown)
        threading.Thread(target=web.serve_forever, daemon=True).start()
        base = f'http://127.0.0.1:{web.server_port}/siege-replay/'
        index = json.loads((GAME.root / 'replay/data/index.json').read_bytes())
        self.assertEqual([row['id'] for row in index], list(MAPS))
        paths = {name: GAME.root / 'replay' / name
                 for name in ('viewer.html', 'main.js', 'styles/toy.js', *('data/' + row['file'] for row in index))}
        paths['three/OrbitControls.js'] = public_match.CHAIN.root / 'replay/three/OrbitControls.js'
        for name, path in paths.items():
            with self.subTest(name=name), urlopen(base + name) as response:
                self.assertEqual(response.read(), path.read_bytes())
        for name in ('../rules.json', '%2e%2e/native/referee.cpp', 'missing.js'):
            with self.subTest(name=name), self.assertRaises(HTTPError) as caught:
                urlopen(base + name)
            self.assertEqual(caught.exception.code, 404)
            caught.exception.close()


if __name__ == '__main__':
    unittest.main()
