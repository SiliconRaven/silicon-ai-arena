"""Offline tests for Element Arena. Never compile or start an entrant."""
import gzip
import hashlib
from http.server import ThreadingHTTPServer
import io
import json
import threading
import unittest
from unittest.mock import patch
from urllib.error import HTTPError
from urllib.request import urlopen
import zipfile

from arena import ROOT, element_match, package, public_match, tournament
import server

GAME = public_match.GAMES['element']
LEDGER = ROOT / 'results/ledgers/element'


def finished(places, kills):
    """The part of a match document that decides the scores."""
    ranks = [places.index(p+1) for p in range(len(places))]
    return {'META': {'rules': GAME.rules}, 'EVNT': [{'type': 'match_end', 'kills': kills}], 'RSLT': {'ranks': ranks}}


class ElementTest(unittest.TestCase):
    def test_rosters_match_the_published_programs_and_results(self):
        names = {p['id']: p['name'] for p in json.loads((LEDGER / 'standings.json').read_bytes())['players']}
        second, first = (json.loads((GAME.root / folder / 'roster.json').read_bytes())
                         for folder in ('entrants', 'entrants-extra'))
        self.assertEqual({r['id'] for r in second}, {f'{p}-r2' for p in names if p not in ('helium', 'opus56')})
        self.assertEqual({r['id'] for r in first}, {f'{p}-r1' for p in names})
        for folder, rows in (('entrants', second), ('entrants-extra', first)):
            self.assertEqual({p.parent.name for p in (GAME.root / folder).glob('*/*')}, {r['id'] for r in rows})
            for row in rows:
                with self.subTest(id=row['id']):
                    source = (GAME.root / folder / row['id'] / 'bot.cpp').read_bytes()
                    self.assertEqual(hashlib.sha256(source).hexdigest(), row['source_sha256'])
                    self.assertEqual(row.get('short', row['name']), names[row['id'][:-3]])
        late = [r for r in first if r.get('rerun')]
        self.assertEqual([r['id'] for r in late], ['helium-r1', 'opus56-r1'])
        self.assertTrue(all('不排名' in r['version'] for r in late))

    def test_scores_equal_the_official_ledger(self):
        seen = set()
        with gzip.open(LEDGER / 'r2.jsonl.gz', 'rt', encoding='utf-8') as lines:
            for i, line in enumerate(lines):
                if i % 997:
                    continue
                row = json.loads(line)
                seen.add(len(row['seats']))
                self.assertEqual(element_match.tally(finished(row['places'], row['knockouts'])),
                                 {'scores': row['scores'], 'kills': row['knockouts'], 'ranks': row['places']})
        self.assertEqual(seen, {2, 4, 8})

    def test_rules_and_wire_format(self):
        field = element_match.maps(GAME.root)[0]
        rules = element_match.match_rules(GAME.rules, field, 5)
        self.assertEqual((rules['teams']['count'], rules['teams']['size'], rules['map']), (5, 1, field))
        self.assertNotIn('map', GAME.rules)
        self.assertEqual(element_match.encode({'b': '火', 'a': 1}), '{"a":1,"b":"火"}\n'.encode())
        self.assertEqual(element_match.Seat.action({'do': 'x'}), {'do': 'x'})
        for bad in (float('nan'), float('inf'), '\ud800'):
            with self.subTest(bad=repr(bad)), self.assertRaises(ValueError):
                element_match.Seat.action({'x': bad})

    def test_tournament_pools_and_equal_weight_of_player_counts(self):
        pool, _ = tournament._resolve_ffa_pool(GAME, None, None)
        self.assertEqual(len(pool), 12)
        self.assertTrue(all(row['id'].endswith('-r2') for row in pool))
        first, _ = tournament._resolve_ffa_pool(GAME, ['r1'], None)
        self.assertEqual(len(first), 12)
        self.assertFalse({'helium-r1', 'opus56-r1'} & {row['id'] for row in first})
        named, _ = tournament._resolve_ffa_pool(GAME, ['r1', 'helium-r1', 'opus56-r1'], None)
        self.assertEqual(len(named), 14)

        schedule = tournament._schedule_ffa(GAME, pool[:4], set(), [2, 4], 1, None, 1, 'all', False)
        records = {}
        for match in schedule['matches']:
            n = len(match['seats'])
            places = list(range(1, n+1))
            records[match['index']] = {'index': match['index'], 'status': 'ok', 'seats': match['seats'],
                                       **element_match.tally(finished(places, [0]*n))}
        board = tournament._aggregate(schedule, records)['leaderboard']
        for row in board:
            sizes = {}
            for match in schedule['matches']:
                if row['id'] in match['seats']:
                    seat = match['seats'].index(row['id'])
                    sizes.setdefault(len(match['seats']), []).append(records[match['index']]['scores'][seat])
            self.assertEqual(sorted(sizes), [2, 4])
            self.assertAlmostEqual(row['avg_score'], sum(sum(s)/len(s) for s in sizes.values())/2, places=2)

    def test_workspace_zip_is_complete_and_consistent(self):
        with zipfile.ZipFile(GAME.root / 'workspace.zip') as archive:
            files = {i.filename: archive.read(i) for i in archive.infolist()}
        for listing in ('SHA256.txt', 'workspace/SHA256.txt'):
            base = listing[:-len('SHA256.txt')]
            for line in files[listing].decode().splitlines():
                digest, name = line.split(maxsplit=1)
                with self.subTest(listing=listing, name=name):
                    self.assertEqual(hashlib.sha256(files[base + name.lstrip('*')]).hexdigest(), digest)
        for name in ('engine', 'json', 'player'):
            path = f'native/include/{name}.hpp'
            self.assertEqual(files['workspace/' + path], (GAME.root / path).read_bytes())
        self.assertEqual(files['workspace/RULES.md'], (GAME.root / 'workspace/RULES.md').read_bytes())
        self.assertEqual(files['workspace/bot.cpp'], (GAME.root / 'workspace/baseline/bot.cpp').read_bytes())
        self.assertEqual(json.loads(files['workspace/game/maps.json']),
                         json.loads((GAME.root / 'game/maps.json').read_bytes()))

    def test_packages(self):
        player, audience = package.contents(GAME), package.contents(GAME, with_entrants=True)
        base = 'games/ai-element/'
        for files in (player, audience):
            for name in ('arena/element_match.py', base + 'workspace.zip', base + 'rules.json', base + 'game/maps.json',
                         base + 'replay/viewer.html', base + 'replay/skills.html', base + 'replay/sfx/CREDITS.md',
                         base + 'assets/CREDITS.md', 'games/ai-chain/replay/three/three.module.min.js',
                         'games/ai-chain/replay/three/LICENSE'):
                self.assertIn(name, files)
            self.assertFalse([name for name in files if name.endswith(('.glb', '.png', '.jpg', '.webp'))])
        programs = [name for name in audience if '/entrants' in name and name.endswith('/bot.cpp')]
        self.assertEqual(len(programs), 26)
        self.assertFalse([name for name in player if '/entrants' in name and name.endswith('/bot.cpp')])
        with zipfile.ZipFile(io.BytesIO(package.bundle(GAME, with_entrants=True))) as archive:
            self.assertTrue(all(name.startswith('ai-arena-element/') for name in archive.namelist()))

    def test_console_serves_the_viewer_and_its_shared_files(self):
        quiet = patch.object(server.Handler, 'log_message')
        quiet.start()
        self.addCleanup(quiet.stop)
        web = ThreadingHTTPServer(('127.0.0.1', 0), server.Handler)
        self.addCleanup(web.server_close)
        self.addCleanup(web.shutdown)
        threading.Thread(target=web.serve_forever, daemon=True).start()
        base = f'http://127.0.0.1:{web.server_port}/element-replay/'
        for name, path in {
            'viewer.html': GAME.root / 'replay/viewer.html', 'skills.html': GAME.root / 'replay/skills.html',
            'sfx/ko_1.mp3': GAME.root / 'replay/sfx/ko_1.mp3', 'rules.json': GAME.root / 'rules.json',
            'maps.json': GAME.root / 'game/maps.json',
            'three/three.module.min.js': public_match.CHAIN.root / 'replay/three/three.module.min.js',
        }.items():
            with self.subTest(name=name), urlopen(base + name) as response:
                self.assertEqual(response.read(), path.read_bytes())
        for name in ('../rules.json', '%2e%2e/native/referee.cpp', 'missing.js'):
            with self.subTest(name=name), self.assertRaises(HTTPError) as caught:
                urlopen(base + name)
            self.assertEqual(caught.exception.code, 404)
            caught.exception.close()


if __name__ == '__main__':
    unittest.main()
