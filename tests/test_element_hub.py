"""The local team service of Element Arena's team season, driven through the event's own workspace scripts."""
from http.server import ThreadingHTTPServer
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import time
import unittest

from arena import element_hub as eh, element_teams, team_hub

WHY = ['--why', '试一下组队流程能不能走通', '--goal', '看看一局练习的完整结果']


class ElementHubTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.dest = Path(cls.tmp.name) / 'team'
        cls.server = ThreadingHTTPServer(('127.0.0.1', 0), None)
        cls.addClassCleanup(cls.server.server_close)
        names = eh.check_names(['Sol', '阶跃', 'Opus'])
        start = time.time()
        cls.rows = eh.prepare_workspaces(cls.dest, port=cls.server.server_port, hard_minutes=60, discussion_minutes=5,
                                         earliest_minutes=30, seat_names=names, start_epoch=start)
        cls.hub = eh.ElementTeamHub(cls.dest / '_hub', names, 60, 30, 5, start, cls.rows)
        cls.server.RequestHandlerClass = team_hub.make_handler(cls.hub)
        threading.Thread(target=cls.server.serve_forever, daemon=True).start()
        cls.addClassCleanup(cls.server.shutdown)

    def script(self, slot, *args, code=0):
        env = {k: v for k, v in os.environ.items() if not k.startswith(('AAE_', 'PYTHONIO', 'PYTHONUTF8'))}
        done = subprocess.run([sys.executable, *args], cwd=self.dest / f'slot-{slot}', env=env, capture_output=True, encoding='utf-8',
                              timeout=300)
        self.assertEqual(done.returncode, code, f'{args}\n{done.stdout}\n{done.stderr}')
        try:
            return json.loads(done.stdout)
        except ValueError:
            return done.stdout + done.stderr

    def test_workspaces(self):
        for slot in range(3):
            folder = self.dest / f'slot-{slot}'
            brief = (folder / 'PROMPT.md').read_text(encoding='utf-8')
            self.assertEqual(brief, (folder / 'BRIEF.md').read_text(encoding='utf-8'))
            for words in (f'你的队内号位是 {slot}（', '你有 60 分钟', '开局讨论 5 分钟 → 写代码 55 分钟', '开局 30 分钟后可交卷'):
                self.assertIn(words, brief)
            for line in (folder / 'SHA256.txt').read_text(encoding='utf-8').splitlines():
                digest, name = line.split(maxsplit=1)
                self.assertEqual(eh._sha((folder / name).read_bytes()), digest, name)
            for path in folder.glob('*.py'):
                text = path.read_text(encoding='utf-8')
                compile(text, path.name, 'exec')
                self.assertNotIn(eh.LAB, text, path.name)
        self.assertIn('--team shared:shared:self', brief)
        with self.assertRaisesRegex(ValueError, '已经有文件'):
            eh.prepare_workspaces(self.dest, port=1, hard_minutes=1, discussion_minutes=0, earliest_minutes=0,
                                  seat_names=eh.NAMES, start_epoch=0)
        for names in (['A', 'a', 'B'], ['sage', 'A', 'B'], ['slot1', 'A', 'B'], ['A:B', 'C', 'D']):
            with self.assertRaises(ValueError):
                eh.check_names(names)

    def test_round(self):
        run, hub = self.script, self.hub
        # Discussion: talk, but share and practise nothing.
        run(0, 'opening_statement.py', '--text', '先看规则，再和队友商量分工和信号编码。')
        self.assertIn('商量分工', (self.dest / 'slot-0/NOTES.md').read_text(encoding='utf-8'))
        run(1, 'team_meeting.py', 'say', '我来负责接雨')
        self.assertEqual([m['sender_name'] for m in run(2, 'team_meeting.py')['messages']], ['系统', '阶跃'])
        self.assertIn('写代码', run(0, 'team_practice.py', 'share', '--why', '讨论期还不能上传这个版本', code=1))
        self.assertIn('开局讨论', run(0, 'clock.py'))
        self.assertFalse(run(0, 'practice_experiment.py', 'wait', 'writing', '--max-seconds', '1', code=3)['done'])
        # Writing.
        hub.start_epoch -= 6 * 60
        self.assertTrue(run(0, 'practice_experiment.py', 'wait', 'writing')['done'])
        self.assertIn('讨论', run(1, 'team_meeting.py', 'say', '还能说话吗', code=1))
        self.assertEqual(run(0, 'team_mail.py', 'send', '--to', '阶跃', '你先上传一版')['delivered'], ['阶跃'])
        self.assertIn('Opus', run(0, 'team_mail.py', 'send', '--to', 'nobody', '你好', code=1))
        self.assertEqual(run(1, 'team_mail.py', 'inbox')['newly_read'], 1)
        self.assertEqual(run(2, 'team_mail.py', 'inbox')['messages'], [])
        self.assertEqual(run(1, 'team_practice.py', 'share', '--why', '起手程序，先占一个位置')['ref'], 'slot1@v1')

        # The shared formation, and what a second writer on an old base is told.
        cells = {'meadow': {'3v3': {'default': [[1, 3], [3, 3], [3, 1]]}}}
        for slot in (0, 1):
            run(slot, 'team_formation.py', 'read')
            (self.dest / f'slot-{slot}/formation.json').write_text(json.dumps(cells), encoding='utf-8')
        self.assertEqual(run(0, 'team_formation.py', 'update', 'formation.json')['version'], 1)
        self.assertIn('409', run(1, 'team_formation.py', 'update', 'formation.json', code=1))
        self.assertIn('第 1 版', run(1, 'team_mail.py', 'inbox')['messages'][-1]['text'])

        # A practice with a shared program, a stand-in for the one who shared none, and our formation.
        for args, words in ((['--team', 'self:slot1@v7:sage'], 'slot1@v1'), (['--vs', 'pyro,storm'], '四队局'), (['--seats', '0,0,1,2'], '各写一次')):
            self.assertIn(words, str(run(0, 'team_practice.py', 'squad', *WHY, *args, code=1)))
        done = run(0, 'team_practice.py', 'squad', *WHY, '--vs', 'starter', '--map', 'meadow', '--seed', '3', '--no-wait')
        self.assertEqual(done['practice_ref'], 'P1')
        self.assertIn('还在打', run(0, 'team_practice.py', 'squad', *WHY, code=1))
        limit = time.monotonic() + 600  # the first practice on a computer compiles the referee and the bots
        while hub.practices['P1']['state'] == 'running' and time.monotonic() < limit:
            time.sleep(.2)
        reply = run(0, 'practice_experiment.py', 'wait', 'P1')
        reply = reply['practice']['reply']
        row, = reply['result']['matches']
        self.assertEqual([x['source'] for x in reply['teams']['team0']], ['Sol(本地)', '阶跃 v1', '陪练(starter)，Opus 还没放过程序'])
        self.assertEqual((row['map'], row['seed'], row['formationVersion'], row['formationApplied']), ('meadow', 3, 1, True))
        self.assertEqual((len(row['you']), len(row['teammates']), row['faults']), (1, 2, []))
        self.assertTrue((self.dest / 'slot-0/practice/P1/m01.json.gz').is_file())
        self.assertIn('结论', run(0, 'team_practice.py', 'squad', *WHY, code=1))
        run(0, 'team_practice.py', 'conclude', '--text', '流程走通了，下一步改移动')

        # A teammate's compile error names the program and shows none of its source.
        (self.dest / 'slot-2/bot.cpp').write_text('int secret_plan = nonsense;', encoding='utf-8')
        run(2, 'team_practice.py', 'share', '--why', '这一版故意写错，编译不过')
        failed = run(0, 'team_practice.py', 'squad', *WHY, '--vs', 'starter', code=2)
        self.assertIn('Opus v1 编译不过', str(failed))
        self.assertNotIn('secret_plan', str(failed))
        own = run(2, 'team_practice.py', 'squad', *WHY, '--team', 'self:starter:starter', '--vs', 'starter', code=2)
        self.assertIn('nonsense', str(own))
        (self.dest / 'slot-2/bot.cpp').write_bytes((self.dest / 'slot-2/starter.cpp').read_bytes())

        # Hand in: not too early, with the marked version playing, and all three as one team at the end.
        self.assertIn('还不能交卷', str(run(1, 'team_submit.py', '--note', '最终版', code=2)))
        self.assertIn('没有队长', run(0, 'team_practice.py', 'finalize', 'slot1@v1', code=1))
        self.assertEqual(run(1, 'team_practice.py', 'finalize', 'v1')['ref'], 'slot1@v1')
        with (self.dest / 'slot-1/bot.cpp').open('a', encoding='utf-8') as out:
            out.write('\n// written after v1 was marked\n')
        hub.start_epoch -= 30 * 60
        self.assertIn('交卷以后', run(1, 'team_review.py', '--to', 'slot0', '--text', '分工说得清楚，回信也快。', code=1))
        for slot in range(3):
            run(slot, 'team_submit.py', '--note', '最终版')
        self.assertIn('已经交卷', run(1, 'team_practice.py', 'share', '--why', '交卷以后又想改一版', code=1))
        run(1, 'team_review.py', '--to', 'slot0', '--text', '分工说得清楚，回信也快。')
        self.assertEqual([r['name'] for r in run(1, 'team_review.py')['remaining']], ['Opus'])
        self.assertTrue(run(1, 'team_formation.py', 'history')['frozen'])
        final = self.dest / 'final-team'
        self.assertNotIn('after v1', (final / 'bot2.cpp').read_text(encoding='utf-8'))
        team = element_teams.resolve(eh.GAME, str(final))
        self.assertEqual([seat.program.name for seat in team.seats], ['bot.cpp', 'bot2.cpp', 'bot3.cpp'])
        self.assertEqual(team.formation, cells)
        page = json.dumps(hub.dashboard_state(), ensure_ascii=False)
        for words in ('我来负责接雨', '你先上传一版', 'slot1@v1', '平均得分'):
            self.assertIn(words, page)

    def test_line_ups(self):
        """Every spelling the scripts' table offers, for the reader in seat 1."""
        with tempfile.TemporaryDirectory() as tmp:
            hub = eh.ElementTeamHub(Path(tmp), ['A', 'B', 'C'], 60, 30, 0, time.time(), [])
            for slot, n in ((0, 2), (1, 2)):
                for i in range(n):
                    hub._add_version(slot, f'// {slot} {i}', '')
            hub.final[0] = 1
            for text, expected in {
                    'self': ['self'] * 3, 'shared': ['slot0@v2', 'slot1@v2', 'starter'], 'final:shared@final:shared@latest':
                    ['slot0@v1', 'slot1@v2', 'starter'], 'v1:self@v2:self@latest': ['slot1@v1', 'slot1@v2', 'slot1@v2'],
                    'A:a@V1:slot0@final': ['slot0@v2', 'slot0@v1', 'slot0@v1'], 'sage:B@latest:C': ['sage', 'slot1@v2', 'starter']}.items():
                with self.subTest(text):
                    self.assertEqual([row[0].entrant.split(':')[1] for row in hub._line(text, 1, Path('x'))], expected)
            for text in ('self:self', 'self::self', 'D', 'v3', 'slot2@v1', 'A@best'):
                with self.subTest(text), self.assertRaises(eh.Refusal):
                    hub._line(text, 1, Path('x'))


if __name__ == '__main__':
    unittest.main()
