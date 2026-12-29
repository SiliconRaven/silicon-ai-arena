"""Shared audit contract. Only synthetic inputs and bundled practice squads."""
import asyncio
import copy
from importlib import import_module
import io
import json
import unittest
from contextlib import redirect_stderr
from unittest.mock import Mock, patch

from arena import audit, package, play, public_match


class Contract(unittest.TestCase):
    def test_installed_games_and_package_have_adapters(self):
        self.assertEqual(set(public_match.GAMES), set(audit.ADAPTERS))
        for _, module in audit.ADAPTERS.values():
            self.assertIn(f'arena/{module}.py', package.SHARED_FILES)
            self.assertTrue(callable(import_module('arena.' + module).verify))
        for file in ('audit.py', 'audit_native.cpp', 'audit_chain.py'):
            self.assertIn('arena/' + file, package.SHARED_FILES)

    def test_prepare_does_not_record(self):
        with redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as error:
            play.main(['element', '--prepare', 'unused', '--audit'])
        self.assertEqual(error.exception.code, 2)

    def test_contract_rejects_bad_data_before_dispatch(self):
        trace = audit.begin('dungeon', 0, '0' * 64, {})
        audit.record(trace, [None], [None])
        doc = {'AUDIT': trace, 'frames': [{}, {}]}
        self.assertEqual(audit.validate(doc), ('dungeon', 'audit_dungeon', 0))
        for key, value in [('game', '../x'), ('protocol', 'Q1/A1'), ('schema', 'aae.audit/9'),
                           ('seed', True), ('seed', -1), ('seed', 2**31), ('steps', [])]:
            with self.subTest(key=key, value=value), self.assertRaises(ValueError):
                audit.validate(dict(doc, AUDIT=dict(trace, **{key: value})))
        with self.assertRaisesRegex(ValueError, '重复'):
            json.loads('{"a":1,"a":2}', object_pairs_hook=audit.unique_keys)
        with self.assertRaisesRegex(ValueError, '非有限'):
            audit.load(Mock(**{'read_bytes.return_value': b'{"score":NaN}'}))
        with self.assertRaises(ValueError):
            audit.digest([float('nan')])
        with self.assertRaisesRegex(ValueError, 'turn=3'):
            audit.inputs_at(trace['steps'][0], 3, 2)


class DungeonFaults(unittest.TestCase):
    def run_match(self, response):
        runner = import_module('games.ai-dungeon.runner')
        folder = public_match.DUNGEON.root / 'workspace/baseline'
        with patch.object(runner, 'Seat') as player:
            player.return_value.order.side_effect = response
            doc = runner.run([('a', folder), ('b', folder)], 1, audit=True)
        return json.loads(json.dumps(doc))

    def test_strikes_and_elimination(self):
        doc = self.run_match(ValueError('diagnostic'))
        steps = doc['AUDIT']['steps']
        self.assertEqual(len(steps), doc['header']['rules']['max_strikes'])
        self.assertEqual(steps[-1]['faults'], [0, 1])
        self.assertNotIn('diagnostic', json.dumps(doc))
        self.assertEqual(asyncio.run(audit.verify(doc)), len(steps))
        steps[-1]['faults'] = []
        with self.assertRaisesRegex(ValueError, 'faults'):
            asyncio.run(audit.verify(doc))
        step = steps[0]
        step['inputs'][0]['orders'] = {'0-avatar': {'move': ['S']}}
        step['inputsSha256'][0] = audit.digest(step['inputs'][0])
        with self.assertRaisesRegex(ValueError, r'turn=0 inputs\[0\]'):
            asyncio.run(audit.verify(doc))

    def test_unit_errors_are_scrubbed_and_replayed(self):
        errors = [json.dumps(dict(turn=0, orders={}, errors={f'{i}-avatar': 'diagnostic'})) for i in range(2)]
        doc = self.run_match([*errors, *[ValueError()] * 20])
        self.assertNotIn('diagnostic', json.dumps(doc))
        steps = doc['AUDIT']['steps']
        self.assertEqual(steps[0]['inputs'][0]['orders']['0-avatar'], {'error': 'program_error'})
        self.assertEqual(asyncio.run(audit.verify(doc)), len(steps))
        other = copy.deepcopy(doc)
        other['AUDIT']['steps'][0]['inputs'][0]['orders'].clear()
        with self.assertRaisesRegex(ValueError, 'turn=0 inputs'):
            audit.compare_verified(doc, other)
