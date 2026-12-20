"""机甲赛果离线校验，不启动裁判或选手程序。"""
import gzip
import hashlib
import json
from pathlib import Path
import shutil
import tempfile
import unittest
from unittest.mock import patch

from arena import ledger_mech as mech


class MechLedgerTests(unittest.TestCase):
    def test_complete_scorebook(self):
        counts = mech.verify()
        self.assertEqual(counts, {'机甲团体赛第一轮': 1344, '机甲团体赛第二轮': 1344, '机甲单人双机赛': 5760})
        self.assertEqual(sum(counts.values()), 8448)

    def test_public_seats_and_columns(self):
        roster = json.loads((mech.ROOT / 'games/ai-mech/entrants/roster.json').read_bytes())
        by_id = {seat['id']: seat for seat in roster}
        used = set()
        for stage, _, _, _, _ in mech.STAGES:
            raw = (mech.DATA / (stage + '.jsonl.gz')).read_bytes()
            self.assertEqual(raw[4:8], bytes(4))  # deterministic gzip mtime
            for line in gzip.decompress(raw).splitlines():
                row = json.loads(line)
                self.assertEqual(set(row), {'id', 'seed', 'map', 'lanes', 'seats', 'team_hp',
                                            'winner', 'points', 'rerun'})
                used.update(row['seats'])
                seats = [by_id[ident] for ident in row['seats']]
                self.assertEqual([s['round'] for s in seats], [stage] * 4)
                self.assertEqual([s['seat'] for s in seats],
                                 [0, 1, 1, 0] if row['lanes'] == 'crossed' else [0, 1, 0, 1])
                self.assertEqual(seats[0]['team'], seats[1]['team'])
                self.assertEqual(seats[2]['team'], seats[3]['team'])
                self.assertNotEqual(seats[0]['team'], seats[2]['team'])
        self.assertEqual(used, set(by_id))
        self.assertEqual(len(used), 64)

    def test_changed_files_rejected(self):
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp) / 'data'
            shutil.copytree(mech.DATA, directory)
            with patch.object(mech, 'DATA', directory):
                for name in mech.DATA_HASHES:
                    path = directory / name
                    raw = path.read_bytes()
                    path.write_bytes(raw + b' ')
                    with self.subTest(file=name), self.assertRaisesRegex(ValueError, 'SHA-256'):
                        mech.verify()
                    path.write_bytes(raw)

    def test_wrong_game_even_with_updated_digest(self):
        file = 'team1.jsonl.gz'
        records = [json.loads(line) for line in gzip.decompress((mech.DATA / file).read_bytes()).splitlines()]
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp) / 'data'
            shutil.copytree(mech.DATA, directory)
            for change, error in [
                ({'id': records[0]['id']}, '对位'),
                ({'seats': records[0]['seats']}, '对位'),
                ({'points': [5, 5]}, '积分'),
                ({'winner': True}, '胜方'),
                ({'rerun': not records[1]['rerun']}, '重赛'),
                ({'team_hp': [100, 0]}, '分榜'),
            ]:
                altered = records.copy()
                altered[1] = records[1] | change
                raw = gzip.compress(b'\n'.join(json.dumps(r).encode() for r in altered), mtime=0)
                (directory / file).write_bytes(raw)
                with self.subTest(change=change), patch.object(mech, 'DATA', directory), \
                        patch.dict(mech.DATA_HASHES, {file: hashlib.sha256(raw).hexdigest()}), \
                        self.assertRaisesRegex(ValueError, error):
                    mech.verify()

    def test_wrong_tables_even_with_updated_digest(self):
        name = 'standings.json'
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp) / 'data'
            shutil.copytree(mech.DATA, directory)
            for field, error in [('versus', '交手积分'), ('rate', '分榜'), ('weighted_rate', '综合榜')]:
                doc = json.loads((mech.DATA / name).read_bytes())
                if field == 'weighted_rate':
                    doc['overall'][0][field] = 1.0
                elif field == 'versus':
                    doc['stages']['team1']['table'][0][field][1] += 10
                else:
                    doc['stages']['team2']['table'][0][field] = 0.1
                raw = json.dumps(doc).encode()
                (directory / name).write_bytes(raw)
                with self.subTest(field=field), patch.object(mech, 'DATA', directory), \
                        patch.dict(mech.DATA_HASHES, {name: hashlib.sha256(raw).hexdigest()}), \
                        self.assertRaisesRegex(ValueError, error):
                    mech.verify()
