"""Audit only the bundled Chain referee and sparring players."""
import asyncio
import copy
import json
import unittest

from arena import audit_chain, chain_match as chain, native_match, package, public_match


class AuditOptions(unittest.TestCase):
    def test_only_chain(self):
        with self.assertRaisesRegex(ValueError, '链球'):
            public_match.play([], 1, 1, game=public_match.GAMES['element'], audit=True)
        self.assertIn('arena/audit_chain.py', package.SHARED_FILES)

    def test_legacy_replay(self):
        with self.assertRaisesRegex(ValueError, '--audit'):
            audit_chain.validate({'schema': 'aae.replay/1'})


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
        field, = chain.schedule(game.root, 'meadow_village')
        replay = asyncio.run(chain.run_match(setup, [name for name, _ in bots], game.rules,
                                             field, 20000, audit=True))
        cls.doc = json.loads(json.dumps(replay))

    def test_resimulation(self):
        self.assertFalse(self.doc['RSLT']['faults'])
        self.assertEqual(asyncio.run(audit_chain.verify(self.doc)), self.doc['RSLT']['turns'])

    def test_divergence(self):
        for path, value, message in [
            (('META', 'seed'), 42, 'META.sha256'),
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

    def test_truncated_at_consistent_lengths(self):
        doc = copy.deepcopy(self.doc)
        for array in (doc['ACTN'], doc['FRAM'], doc['AUDIT']['steps']):
            array.pop()
        doc['RSLT']['turns'] -= 1
        with self.assertRaisesRegex(ValueError, 'done'):
            asyncio.run(audit_chain.verify(doc))
