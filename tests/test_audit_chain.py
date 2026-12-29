"""Audit the bundled Chain referee with sparring and synthetic players only."""
import asyncio
import copy
import io
import json
import sys
import unittest
from contextlib import redirect_stderr
from unittest.mock import Mock, patch
from zipfile import ZipFile

from arena import audit, audit_chain, chain_match as chain, native_match, public_match


class AuditOptions(unittest.TestCase):
    def test_legacy_replay(self):
        with self.assertRaisesRegex(ValueError, '--audit'):
            audit_chain.validate({'schema': 'aae.replay/1'})

    def test_practice_and_local_referee_share_gameplay(self):
        root = public_match.CHAIN.root
        with ZipFile(root / 'workspace.zip') as archive:
            for path in ('referee.cpp', 'include/engine.hpp', 'include/json.hpp'):
                local = (root / 'native' / path).read_bytes()
                self.assertEqual(archive.read('workspace/native/' + path), local)
                if path.startswith('include/'):
                    self.assertEqual(archive.read('workspace/' + path), local)
            self.assertEqual(json.loads(archive.read('workspace/game/maps.json')),
                             json.loads((root / 'game/maps.json').read_bytes()))
            rules = dict(public_match.CHAIN.rules)
            rules.pop('practice')  # Only the local practice limit differs.
            self.assertEqual(json.loads(archive.read('workspace/game/rules.json')), rules)

    def test_invalid_turn_and_timeout_disable_future_requests(self):
        for outcome in (False, 0.0, 1, asyncio.TimeoutError()):
            with self.subTest(outcome=outcome), patch.object(chain, 'exchange') as exchange:
                if isinstance(outcome, Exception):
                    exchange.side_effect = outcome
                    reason = '响应超时'
                else:
                    exchange.return_value = chain.encode(dict(proto=chain.PROTO, t='act', turn=outcome, act={}))
                    reason = '动作格式或回合号有误'
                seat = chain.Seat(Mock(returncode=None), 0)
                self.assertEqual(asyncio.run(seat.request({'turn': 0})), {})
                self.assertEqual(seat.fault, dict(seat=0, turn=0, reason=reason))
                self.assertEqual(asyncio.run(seat.request({'turn': 1})), {})
                exchange.assert_awaited_once()


class NativeAudit(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        try:
            native_match.compiler()
        except SystemExit as exc:
            raise unittest.SkipTest(str(exc))
        game = public_match.CHAIN
        bots = public_match.select(None, ['brawler', 'anchor'], game=game)
        setup = chain.prepare(game.root, bots)
        cls.referee = setup[0]
        field, = chain.schedule(game.root, 'meadow_village')
        replay = asyncio.run(chain.run_match(setup, [name for name, _ in bots], game.rules,
                                             field, 20000, audit=True))
        cls.doc = json.loads(json.dumps(replay))

    def test_resimulation(self):
        self.assertFalse(self.doc['RSLT']['faults'])
        self.assertEqual(asyncio.run(audit_chain.verify(self.doc)), self.doc['RSLT']['turns'])

    def test_legacy_chain_schema(self):
        old = copy.deepcopy(self.doc)
        trace = old['AUDIT']
        trace['schema'] = audit.LEGACY_CHAIN
        for field in ('game', 'protocol', 'seed', 'settlement'):
            del trace[field]
        self.assertEqual(asyncio.run(audit.verify(old)), old['RSLT']['turns'])
        audit_chain.compare_verified(self.doc, old)

    def test_divergence(self):
        for path, value, message in [
            (('META', 'seed'), 42, 'META.sha256'),
            (('AUDIT', 'schema'), 'unsupported', 'AUDIT.schema'),
            (('AUDIT', 'initSha256', 1), '', r'initSha256\[1\]'),
            (('RSLT', 'faults'), [{'seat': 32, 'turn': 1, 'reason': '响应超时'}], 'RSLT.faults'),
            (('FRAM', 0, 'players', 0, 'x'), 1e-9, r'FRAM\[0\]'),
            (('ACTN', 0, 'turn'), False, 'turn=0 ACTN.turn'),
            (('AUDIT', 'steps', 1, 'obsSha256', 0), '', r'turn=1 obsSha256\[0\]'),
            (('AUDIT', 'steps', 2, 'inputs', 0, 'stance'), 12, 'turn=2 inputsSha256'),
            (('ACTN', 1, 'seats', '0', 'effectiveAction', 'stance'), 9, 'turn=1 ACTN.seats.0'),
            (('FRAM', 3), {}, 'turn=2 FRAM'),
            (('EVNT', 0), {}, 'EVNT'),
            (('RSLT', 'scores', '0'), -1, 'RSLT.scores.0'),
        ]:
            with self.subTest(path=path):
                doc = copy.deepcopy(self.doc)
                obj = doc
                for key in path[:-1]:
                    obj = obj[key]
                obj[path[-1]] = value
                with self.assertRaisesRegex(ValueError, message):
                    asyncio.run(audit_chain.verify(doc))

    def test_faults_and_fallbacks(self):
        # Fail at init, exit on the first obs, then reject a non-numeric control on turn 1.
        def script(*replies):
            program = "import sys\nfor reply in sys.argv[1:]:\n input()\n print(reply, flush=True)"
            return [sys.executable, '-c', program, *(json.dumps(dict(proto=chain.PROTO, **r)) for r in replies)]

        ready = dict(t='ready')
        commands = [script(dict(t='busy')), script(ready),
                    script(ready, dict(t='act', turn=0, act={}), dict(t='act', turn=1, act={'stance': True}))]
        game = public_match.CHAIN
        doc = asyncio.run(chain.run_match((self.referee, commands), ['a', 'b', 'c'], game.rules,
                                           chain.maps(game.root)[0], 1, audit=True))
        self.assertEqual([(f['turn'], f['reason']) for f in doc['RSLT']['faults']],
                         [(-1, '未就绪'), (0, '程序退出或输出无效'), (1, '动作参数有误')])
        steps = doc['AUDIT']['steps']
        self.assertEqual(steps[0]['inputs'], [{}, {}, chain.Seat.action({})])
        self.assertEqual(steps[2]['obsSha256'], [None, None, None])
        self.assertEqual(asyncio.run(audit_chain.verify(doc)), len(steps))
        steps[2]['inputs'][1] = chain.Seat.action({})
        steps[2]['inputsSha256'][1] = chain.digest(steps[2]['inputs'][1])
        with self.assertRaisesRegex(ValueError, r'turn=2 inputs\[1\]'):
            asyncio.run(audit_chain.verify(doc))

    def test_cross_build_is_explicit_and_still_checks_frames(self):
        doc = copy.deepcopy(self.doc)
        doc['AUDIT']['refereeSha256'] = '0' * 64
        with self.assertRaisesRegex(ValueError, '--allow-different-referee'):
            asyncio.run(audit_chain.verify(doc))
        with redirect_stderr(io.StringIO()) as warning:
            asyncio.run(audit_chain.verify(doc, allow_different_referee=True))
            self.assertIn('SHA-256', warning.getvalue())
            doc['FRAM'][1]['players'][0]['x'] += 1e-9
            with self.assertRaisesRegex(ValueError, 'turn=0 FRAM'):
                asyncio.run(audit_chain.verify(doc, allow_different_referee=True))

    def test_compare_inputs_before_clamping(self):
        other = copy.deepcopy(self.doc)
        audit_chain.compare_verified(self.doc, other)
        step = other['AUDIT']['steps'][0]
        self.assertEqual(step['inputs'][0]['whip_power'], 0)
        step['inputs'][0]['whip_power'] = -1
        step['inputsSha256'][0] = chain.digest(step['inputs'][0])
        asyncio.run(audit_chain.verify(other))  # Same effective action, so identical physics.
        with self.assertRaisesRegex(ValueError, r'turn=0 inputs\[0\].whip_power'):
            audit_chain.compare_verified(self.doc, other)

    def test_truncated_at_consistent_lengths(self):
        doc = copy.deepcopy(self.doc)
        for array in (doc['ACTN'], doc['FRAM'], doc['AUDIT']['steps']):
            array.pop()
        doc['RSLT']['turns'] -= 1
        with self.assertRaisesRegex(ValueError, 'done'):
            asyncio.run(audit_chain.verify(doc))
