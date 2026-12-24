"""The local team service of Element Arena's team season, started by `python -m arena.team_hub --game element-teams`.

It answers the event's own workspace scripts (team_meeting.py, team_mail.py, team_practice.py, team_formation.py,
practice_experiment.py, clock.py ...) for one team of three. `prepare_workspaces` unpacks one folder per seat and points
those scripts at it. Practices are played with the local runner, so only run programs you trust.
"""
from __future__ import annotations

import ast
import asyncio
import base64
from collections import Counter
import datetime
import gzip
import hashlib
import json
from pathlib import Path
import re
import secrets
import threading
import time
import zipfile

from arena import chain_match, element_formation as formation, element_match, element_teams, native_match, public_match
from arena.element_teams import SIZE, STYLES

GAME = public_match.ELEMENT_TEAMS
NAMES = ['队员A', '队员B', '队员C']
MAX_SOURCE = 256 * 1024
MODES = {2: '3v3', 4: '3v3v3v3'}  # The formal sizes. A practice plays one of them.
PHASES = {'opening': '开局讨论', 'first_half': '写代码', 'ended': '已结束'}
RESERVED = {*STYLES, 'self', 'shared', 'final', 'latest', 'all'}
LAB = '/home/agent/.mech-lab'
UTF8 = 'import sys as _sys\nfor _s in (_sys.stdout, _sys.stderr):\n    _s.reconfigure(encoding="utf-8", errors="replace")\n'


class Refusal(Exception):
    """An answer that says no, with its reason."""

    def __init__(self, message, status=400, **more):
        super().__init__(message)
        self.status, self.reply = status, {'ok': False, **more, 'message': message}


def _utc(epoch=None):
    now = datetime.datetime.now(datetime.timezone.utc) if epoch is None else datetime.datetime.fromtimestamp(epoch, datetime.timezone.utc)
    return now.isoformat(timespec='seconds')


def _sha(data):
    return hashlib.sha256(data).hexdigest()


def _dump(value):
    return json.dumps(value, ensure_ascii=False, sort_keys=True, separators=(',', ':'))


# --- Workspaces ----------------------------------------------------------------------------------------------------

def _replace(text, old, new, where):
    if old not in text:
        raise ValueError(f'workspace.zip 里的 {where} 和预期不同，找不到：{old}')
    return text.replace(old, new)


def _line_up(slot, own, *others):
    """`own` in the reader's own position and the others after it, around the table."""
    row = [own, *others]
    return [row[(k - slot) % SIZE] for k in range(SIZE)]


def _brief(text, slot, name, hard, discussion, earliest):
    """The task as the contestant of this seat got it, with this round's times."""
    mate = (slot + 1) % SIZE
    for old, new in (
            ('本地选手，你有 80 分钟', f'{name}，你有 {hard:g} 分钟'),
            ('你的队内号位是 0（', f'你的队内号位是 {slot}（'),
            ('用 `g.board.get(0)` 可读自己', f'用 `g.board.get({slot})` 可读自己'),
            ('`slot1`（对应 `g.board.get(1)`）', f'`slot{mate}`（对应 `g.board.get({mate})`）'),
            ('team_review.py --to slot1', f'team_review.py --to slot{mate}'),
            ('--us you+starter+starter', '--us ' + '+'.join(_line_up(slot, 'you', 'starter', 'starter'))),
            ('--team self:shared:shared', '--team ' + ':'.join(_line_up(slot, 'self', 'shared', 'shared'))),
            ('开局讨论 10 分钟 → 写代码 70 分钟', f'开局讨论 {discussion:g} 分钟 → 写代码 {hard - discussion:g} 分钟'),
            ('开局 40 分钟后可交卷', f'开局 {earliest:g} 分钟后可交卷')):
        text = _replace(text, old, new, 'BRIEF.md')
    return text


def _readme(text, slot):
    mate = (slot + 1) % SIZE
    mixed = ':'.join(_line_up(slot, 'self', f'slot{mate}@v2', 'sage'))
    for old, new in (
            ('--team self:slot1@v2:sage', f'--team {mixed}'),
            ('--us you+starter+starter ', '--us ' + '+'.join(_line_up(slot, 'you', 'starter', 'starter')) + ' '),
            ('--team self:shared:shared', '--team ' + ':'.join(_line_up(slot, 'self', 'shared', 'shared'))),
            ('--side NW --slot 0', f'--side NW --slot {slot}'),
            ('`final`（标定的版本）、`slot1@v2`', f'`final`（标定的版本）、`slot{mate}@v2`')):
        text = _replace(text, old, new, 'README.md')
    return text


def _script(text, slot):
    """A workspace script that looks for the service next to itself, knows its seat, and prints Chinese on any system."""
    text = text.replace(f'Path("{LAB}/clock.json")', 'Path(__file__).resolve().with_name(".team-hub").joinpath("clock.json")')
    text = text.replace(f'Path("{LAB}")', 'Path(__file__).resolve().with_name(".team-hub")')
    text = text.replace('os.environ.get("AAE_SLOT") or 0)', f'os.environ.get("AAE_SLOT") or {slot})')
    for node in ast.parse(text).body:
        if not isinstance(node, (ast.Import, ast.ImportFrom)) and not (isinstance(node, ast.Expr) and isinstance(node.value, ast.Constant)):
            lines = text.splitlines(keepends=True)
            return ''.join(lines[:node.lineno-1]) + UTF8 + ''.join(lines[node.lineno-1:])
    return text


def prepare_workspaces(dest, *, port, hard_minutes, discussion_minutes, earliest_minutes, seat_names, start_epoch):
    """One folder per seat, slot-0 to slot-2. A folder that holds something is never touched."""
    folders = [dest / f'slot-{slot}' for slot in range(SIZE)]
    for folder in folders:
        if folder.exists() and any(folder.iterdir()):
            raise ValueError(f'{folder} 里已经有文件，请换一个 --prepare 目录')
    with zipfile.ZipFile(GAME.root / 'workspace.zip') as zf:
        files = {name.removeprefix('workspace/'): zf.read(name) for name in zf.namelist()
                 if name.startswith('workspace/') and not name.endswith('/')}
    info = []
    for slot, folder in enumerate(folders):
        mine = dict(files)
        for name in ('BRIEF.md', 'PROMPT.md'):
            mine[name] = _brief(files[name].decode('utf-8'), slot, seat_names[slot], hard_minutes, discussion_minutes,
                                earliest_minutes).encode('utf-8')
        mine['README.md'] = _readme(files['README.md'].decode('utf-8'), slot).encode('utf-8')
        for name in files:
            if name.endswith('.py'):
                mine[name] = _script(files[name].decode('utf-8'), slot).encode('utf-8')
        listed = [line.split(maxsplit=1)[1] for line in files['SHA256.txt'].decode('utf-8').splitlines() if line.strip()]
        mine['SHA256.txt'] = ''.join(f'{_sha(mine[name])}  {name}\n' for name in listed).encode('utf-8')
        token = secrets.token_hex(12)
        mine['.team-hub/team.json'] = json.dumps(
            {'team_service_url': f'http://127.0.0.1:{port}', 'team_token': token}).encode('utf-8')
        mine['.team-hub/clock.json'] = json.dumps(
            {'start_epoch': start_epoch, 'hard_seconds': hard_minutes * 60, 'min_seconds': earliest_minutes * 60}).encode('utf-8')
        for name, data in mine.items():
            path = folder / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        (folder / 'bin/referee').chmod(0o755)
        info.append({'slot': slot, 'name': seat_names[slot], 'token': token, 'dir': str(folder.resolve())})
    return info


def check_names(names):
    for name in names:
        if len(name) > 20 or re.search(r'[:,@\s]', name) or name.lower() in RESERVED or re.fullmatch(r'(?i)(slot|v)?\d+', name):
            raise ValueError(f'席位名 {name} 不能用：最多 20 个字，不能含空格、冒号、逗号和 @，也不能和阵容写法重名')
    if len({name.lower() for name in names}) != SIZE:
        raise ValueError(f'需要 {SIZE} 个互不相同的席位名')
    return names


# --- Practice reports ----------------------------------------------------------------------------------------------

def seat_rows(doc, seats):
    """How the players in `seats`, all of one team, did in one match, in the words of the event's own practice report."""
    end = next(e for e in reversed(doc['EVNT']) if e['type'] == 'match_end')
    rate = doc['META']['rules']['match']['tick_rate']
    down = {e['seat']: e for e in doc['EVNT'] if e['type'] == 'ko'}
    casts, rejected = Counter(), Counter()
    for turn in doc['ACTN']:
        for seat in seats:
            act = turn['seats'].get(str(seat), {}).get('effectiveAction') or {}
            if act.get('rejected'):
                rejected[act['rejected']] += 1
            elif act.get('cast'):
                casts['surge' if act['cast'] == 'jet' and act.get('charge') else act['cast']] += 1  # a jet with a spear charge
    players = []
    for row in end['players']:
        if row['seat'] not in seats:
            continue
        player = {'seat': row['seat'], **{k: row[k] for k in ('alive', 'hp', 'kills', 'dealt', 'taken', 'self', 'team_dmg')}}
        if e := down.get(row['seat']):
            player['down'] = {'seconds': round(e['tick'] / rate, 1), 'cause': e['cause'], 'by_seat': e.get('by')}
            if e['kind'] == 'team':
                player['down']['by_teammate'] = True
        players.append(player)
    return {'end': end['reason'], 'you': players, 'casts': dict(casts), 'rejected': dict(rejected),
            'faults': [f for f in doc['RSLT']['faults'] if f['seat'] in seats]}


def _metric(reply, path):
    value = reply
    for key in str(path).split('.'):
        value = value.get(key) if isinstance(value, dict) else None
    return value if type(value) in (int, float) else None


# --- The service ---------------------------------------------------------------------------------------------------

class ElementTeamHub:
    def __init__(self, state_dir, seat_names, hard_minutes, earliest_minutes, discussion_minutes, start_epoch, workspaces, workers=2):
        self.root, self.state_dir = GAME.root, state_dir
        self.programs = state_dir / 'programs'
        self.programs.mkdir(parents=True, exist_ok=True)
        self.lock = threading.RLock()
        self.changed = threading.Condition(self.lock)
        self.names = list(seat_names)
        self.tokens = {row['token']: row['slot'] for row in workspaces}
        self.folders = [Path(row['dir']) for row in workspaces]
        self.start_epoch = start_epoch
        self.hard, self.earliest, self.discussion = hard_minutes * 60, earliest_minutes * 60, discussion_minutes * 60
        self.docs = [json.loads((self.root / 'game' / name).read_text(encoding='utf-8')) for name in ('maps.json', 'modes.json')]
        self.maps = chain_match.maps(self.root)
        self.openings, self.reviews, self.reports = {}, {slot: {} for slot in range(SIZE)}, []
        self.mail, self.meeting, self.read = [], [], {slot: 0 for slot in range(SIZE)}
        self.versions = {slot: [] for slot in range(SIZE)}
        self.final, self.submitted = {}, {}
        self.formation, self.formation_log = {}, []
        self.practices = {}
        self.slots = threading.BoundedSemaphore(workers)  # matches at a time, of all practices together
        self.building = threading.Lock()
        self.final_dir = None
        self._say(None, self._welcome())

    def _welcome(self):
        members = '、'.join(f'{name}(slot{slot})' for slot, name in enumerate(self.names))
        return (f'【开局讨论开始】{self.discussion / 60:g} 分钟。成员（队内号位从 0 开始）：{members}（本场无队长）。交开场白后，先看 BALANCE.md '
                '了解上期单人赛以来的调整，再来会议室讨论各自的想法，可自行商定协作方式和队内信号的含义。'
                '用 python3 team_formation.py preview 查看共享阵型。讨论期外请用队内邮件。每人写自己席位的程序，沟通时不要发大段代码。')

    def auth(self, token):
        return self.tokens.get((token or '').strip())

    # Time

    def elapsed(self):
        return max(0.0, time.time() - self.start_epoch)

    def phase(self):
        now = self.elapsed()
        return 'ended' if now >= self.hard else 'opening' if now < self.discussion else 'first_half'

    def _phase_info(self):
        now, phase = self.elapsed(), self.phase()
        left = max(0.0, self.hard - now)
        part = self.discussion - now if phase == 'opening' else left
        ready = phase == 'first_half' and now >= self.earliest
        words = f'当前阶段：【{PHASES[phase]}】（本段剩 {part / 60:.1f} 分钟，总剩 {left / 60:.1f} 分钟）；'
        words += ('可以改文件' if phase == 'first_half' else '时间到，由赛务收卷' if phase == 'ended' else
                  f'现在请不要改文件，{part / 60:.1f} 分钟后进入【写代码】，要等就运行 python3 practice_experiment.py wait writing')
        if phase != 'ended':
            words += '；可以交卷' if ready else f'；距最早交卷还剩 {max(0.0, self.earliest - now) / 60:.1f} 分钟'
        return {'phase': phase, 'phase_label': PHASES[phase], 'can_edit': phase == 'first_half',
                'elapsed_seconds': round(now, 1), 'phase_remaining_seconds': round(part, 1),
                'total_remaining_seconds': round(left, 1), 'total_seconds': self.hard, 'in_meeting': phase == 'opening',
                'earliest_submit_elapsed_seconds': self.earliest, 'can_submit': ready, 'submit_state': 'now' if ready else 'later',
                'submit_unlock_in_seconds': round(max(0.0, self.earliest - now), 1),
                'submitted_seats': sorted(self.submitted), 'submitted_count': len(self.submitted), 'total_seats': SIZE,
                'reminder': words}

    def _writing(self, slot, what):
        """Refuse what only somebody who is still writing may do."""
        if self.phase() != 'first_half':
            raise Refusal(f'{what}要在写代码阶段做，现在是【{PHASES[self.phase()]}】。', 403, allowed=False)
        if slot in self.submitted:
            raise Refusal(f'你已经交卷，不能再{what}。', 403, allowed=False)

    # Words

    def _save(self):
        """The record of the round, without anybody's source."""
        doc = {'game': GAME.id, 'updated': _utc(), 'start': _utc(self.start_epoch), 'hard_seconds': self.hard,
               'earliest_seconds': self.earliest, 'discussion_seconds': self.discussion, 'seats': self.names,
               'openings': self.openings, 'meeting': self.meeting, 'mail': self.mail, 'reports': self.reports,
               'shared': self.versions, 'final': self.final, 'submitted': self.submitted, 'reviews': self.reviews,
               'formation': self.formation, 'formation_history': self.formation_log,
               'practices': [{**p, 'reply': {**p['reply'], 'result': {**p['reply'].get('result', {}), 'replays': None}}}
                             for p in self.practices.values()]}
        (self.state_dir / 'hub-state.json').write_text(json.dumps(doc, ensure_ascii=False, indent=1), encoding='utf-8')
        self.changed.notify_all()

    def _say(self, slot, text):
        self.meeting.append({'id': len(self.meeting) + 1, 'phase': self.phase(), 'seat_idx': -1 if slot is None else slot,
                             'sender_name': '系统' if slot is None else self.names[slot], 'text': text, 'sent_utc': _utc()})

    def _post(self, slot, recipients, text, system=False):
        self.mail.append({'id': len(self.mail) + 1, 'sender': slot, 'sender_name': '系统' if system else self.names[slot],
                          'recipients': recipients, 'text': text, 'sent_utc': _utc()})

    def _mates(self, slot):
        return [k for k in range(SIZE) if k != slot]

    def _unread(self, slot):
        return sum(slot in m['recipients'] and m['id'] > self.read[slot] for m in self.mail)

    def _member(self, who):
        who = str(who).strip().lower()
        for slot, name in enumerate(self.names):
            if who in (name.lower(), f'slot{slot}', str(slot)):
                return slot
        raise Refusal(f'找不到队友：{who}。可以写：' + '、'.join(f'{name} 或 slot{k}' for k, name in enumerate(self.names)))

    @staticmethod
    def _text(value, least, most, what):
        text = str(value or '').strip()[:most]
        if len(text) < least:
            raise Refusal(f'{what}至少 {least} 个字。')
        return text

    # Requests

    ROUTES = {
        ('GET', '/status'): '_status', ('GET', '/mail/inbox'): '_inbox', ('GET', '/meeting/read'): '_meeting',
        ('GET', '/shared/list'): '_shared', ('GET', '/practice/status'): '_practice_status',
        ('GET', '/review/status'): '_review_status', ('GET', '/formation'): '_formation',
        ('GET', '/formation/history'): '_formation', ('POST', '/opening/submit'): '_open', ('POST', '/mail/send'): '_send',
        ('POST', '/meeting/say'): '_speak', ('POST', '/shared/publish'): '_publish', ('POST', '/shared/finalize'): '_finalize',
        ('POST', '/practice/squad'): '_squad', ('POST', '/practice/result'): '_result',
        ('POST', '/practice/conclude'): '_conclude', ('POST', '/formation/update'): '_formation_update',
        ('POST', '/submit'): '_submit', ('POST', '/review/submit'): '_review', ('POST', '/report'): '_report',
        ('POST', '/wait'): '_wait',
    }

    def _handle(self, method, path, slot, body):
        name = self.ROUTES.get((method, path))
        if not name:
            return 404, {'ok': False, 'error': f'unknown path: {path}'}
        try:
            with self.lock:
                return 200, getattr(self, name)(slot, body if isinstance(body, dict) else {})
        except Refusal as no:
            return no.status, no.reply

    def handle_get(self, path, slot):
        return self._handle('GET', path, slot, {})

    def handle_post(self, path, body, slot):
        return self._handle('POST', path, slot, body)

    def _status(self, slot, body):
        return {'ok': True, **self._phase_info(), 'slot': slot, 'name': self.names[slot], 'unread_mail': self._unread(slot)}

    def _open(self, slot, body):
        again = slot in self.openings
        if not again:
            self.openings[slot] = {'text': self._text(body.get('text'), 15, 3000, '开场白'), 'utc': _utc()}
            self._save()
        return {'ok': True, 'unlocked': True, 'unpacked': again, 'message': '开场白已经交过了。' if again else ''}

    def _meeting(self, slot, body):
        return {'phase_info': self._phase_info(), 'captain_gate': None, 'messages': self.meeting}

    def _speak(self, slot, body):
        if self.phase() != 'opening':
            raise Refusal('会议室只在讨论时间可以发言，这条没有发出。请用 team_mail.py send。', 403)
        self._say(slot, self._text(body.get('text'), 1, 2000, '发言'))
        self._save()
        return {'ok': True, 'phase': self.phase(), 'sender_name': self.names[slot]}

    def _send(self, slot, body):
        text, to = self._text(body.get('text'), 1, 2000, '邮件'), str(body.get('to') or 'all').strip()
        recipients = self._mates(slot) if to.lower() == 'all' else [self._member(to)]
        if recipients == [slot]:
            raise Refusal('不能给自己发邮件。')
        self._post(slot, recipients, text)
        self._save()
        return {'ok': True, 'delivered': [self.names[k] for k in recipients]}

    def _inbox(self, slot, body):
        rows = [{'id': m['id'], 'sender_name': m['sender_name'], 'text': m['text'], 'sent_utc': m['sent_utc'],
                 'was_unread': m['id'] > self.read[slot]} for m in self.mail if slot in m['recipients']]
        self.read[slot] = len(self.mail)
        return {'newly_read': sum(row['was_unread'] for row in rows), 'messages': rows}

    def _report(self, slot, body):
        self.reports.append({**{k: str(v)[:4000] for k, v in body.items()}, 'slot': slot, 'utc': _utc()})
        self._save()
        return {'ok': True, 'message': '已经记下，主持人会在 hub-state.json 里看到。'}

    # Programs

    def _store(self, code):
        """Keep a program under its hash, exactly as it came."""
        if not isinstance(code, str) or not code.strip():
            raise Refusal('没有收到 bot.cpp。')
        data = code.encode('utf-8')
        if len(data) > MAX_SOURCE:
            raise Refusal('bot.cpp 超过 256 KB。')
        digest = _sha(data)
        path = self.programs / digest[:16] / 'bot.cpp'
        if not path.is_file():
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        return digest, path

    def _add_version(self, slot, code, note):
        digest, path = self._store(code)
        number = len(self.versions[slot]) + 1
        row = {'ref': f'slot{slot}@v{number}', 'version': number, 'sha256': digest[:12], 'note': note, 'updated_utc': _utc(),
               'path': str(path)}
        self.versions[slot].append(row)
        return row

    def _publish(self, slot, body):
        self._writing(slot, '上传共享版本')
        row = self._add_version(slot, body.get('code'), self._text(body.get('why'), 10, 300, '--why '))
        self._save()
        return {'ok': True, 'version': row['version'], 'ref': row['ref'], 'is_latest': True, 'sha256': row['sha256'], 'why': row['note']}

    def _shared(self, slot, body):
        rows = []
        for k, name in enumerate(self.names):
            versions, final = self.versions[k], self.final.get(k)
            last = versions[-1] if versions else {}
            rows.append({'slot': k, 'name': name, 'shared': bool(versions), 'version': len(versions), 'latest_ref': last.get('ref'),
                         'final_version': final, 'final_ref': f'slot{k}@v{final}' if final else None,
                         'sha256': last.get('sha256'), 'note': last.get('note', ''), 'updated_utc': last.get('updated_utc'),
                         'versions': [{**{key: v[key] for key in ('ref', 'version', 'sha256', 'note', 'updated_utc')},
                                       'is_latest': v is last, 'is_final': v['version'] == final} for v in versions]})
        return {'shared': rows}

    def _version(self, owner, text):
        """A version somebody shared, by number, or its row for `latest` and `final`. None when there is none yet."""
        rows = self.versions[owner]
        if text in ('latest', 'final'):
            number = self.final.get(owner) if text == 'final' else None
            return rows[number - 1] if number else rows[-1] if rows else None
        number = int(text.removeprefix('v')) if re.fullmatch(r'v?\d{1,6}', text) else 0
        if not 1 <= number <= len(rows):
            have = '、'.join(row['ref'] for row in rows) or '还没有'
            raise Refusal(f'{self.names[owner]}（slot{owner}）没有 {text} 这个版本。已有的版本：{have}', allowed=False)
        return rows[number - 1]

    def _finalize(self, slot, body):
        self._writing(slot, '标定出战版本')
        who, at, text = str(body.get('target') or '').strip().lower().rpartition('@')
        if not at and not re.fullmatch(r'v?\d+|latest', text):
            who, text = text, 'latest'
        owner = self._member(who) if who and who != 'self' else slot
        if owner != slot:
            raise Refusal('本场没有队长，只能标定自己的版本。', 403)
        row = self._version(slot, text or 'latest')
        if row is None:
            raise Refusal('你还没有放进共享池的版本，先运行 share。')
        before, self.final[slot] = self.final.get(slot), row['version']
        note = str(body.get('note') or '').strip()[:200]
        self._save()
        return {'ok': True, 'target_slot': slot, 'target_name': self.names[slot], 'version': row['version'], 'ref': row['ref'],
                'prev_version': before, 'message': f'{self.names[slot]}（slot{slot}）的出战版本定为 v{row["version"]}' + (f'；说明：{note}' if note else '')}

    def _submit(self, slot, body):
        if slot in self.submitted:
            return {'ok': True, 'allowed': True, 'already_submitted': True, 'message': '你已经交过卷了，请用 team_review.py 评价队友。'}
        self._writing(slot, '交卷')
        if self.elapsed() < self.earliest:
            return {'ok': False, 'allowed': False, 'message': f'还不能交卷，再过 {(self.earliest - self.elapsed()) / 60:.1f} 分钟开放。'}
        note = str(body.get('note') or '').strip()[:300]
        digest, _ = self._store(body.get('code'))
        rows = self.versions[slot]
        row = rows[-1] if rows and rows[-1]['sha256'] == digest[:12] else self._add_version(slot, body['code'], note)
        self.submitted[slot] = {'slot': slot, 'name': self.names[slot], 'note': note, 'ts': _utc(), 'version': row['version'],
                                'plays': self.final.get(slot, row['version'])}
        self._post(slot, self._mates(slot), f'{self.names[slot]}（slot{slot}）已交卷，出战版本 v{self.submitted[slot]["plays"]}。{note}', True)
        self._save()
        if len(self.submitted) == SIZE:
            self.collect()
        return {'ok': True, 'allowed': True, 'already_submitted': False, 'notified': [self.names[k] for k in self._mates(slot)],
                'submitted_seats': list(self.submitted.values()), 'review_status': self._review_status(slot, {}),
                'message': '交卷登记成功，已通知队友。离开对话前，请用 team_review.py 逐一评价队友，写法见它的 --help。'}

    def _review_status(self, slot, body):
        rows = [{'slot': k, 'name': self.names[k]} for k in self._mates(slot)]
        done = self.reviews[slot]
        return {'ok': True, 'reviewed': [r for r in rows if r['slot'] in done], 'remaining': [r for r in rows if r['slot'] not in done],
                'all_reviewed': len(done) == len(rows)}

    def _review(self, slot, body):
        target = self._member(body.get('to') or '')
        if target == slot:
            raise Refusal('请评价队友，不用评价自己。')
        if slot not in self.submitted and self.phase() != 'ended':
            raise Refusal('交卷以后才能评价队友。', 403)
        self.reviews[slot][target] = self._text(body.get('text'), 10, 2000, '评价')
        self._save()
        status = self._review_status(slot, {})
        return {'ok': True, 'target_name': self.names[target], 'target_slot': target, 'remaining': status['remaining'],
                'all_reviewed': status['all_reviewed'], 'message': f'已记录你对 {self.names[target]}（slot{target}）的评价。'}

    def collect(self):
        """Put the programs that play and the formation into one folder the other commands take as a team: the marked
        version, else what was handed in, else what is in the workspace now."""
        with self.lock:
            sources = []
            for slot, folder in enumerate(self.folders):
                number = self.final.get(slot) or self.submitted.get(slot, {}).get('version')
                path = Path(self.versions[slot][number - 1]['path']) if number else folder / 'bot.cpp'
                if not path.is_file():
                    return None
                sources.append(path.read_bytes())
            out = self.folders[0].parent / 'final-team'
            out.mkdir(parents=True, exist_ok=True)
            for slot, data in enumerate(sources):
                (out / ('bot.cpp' if not slot else f'bot{slot + 1}.cpp')).write_bytes(data)
            (out / 'formation.json').write_text(json.dumps(self.formation, ensure_ascii=False, indent=1) + '\n', encoding='utf-8')
            self.final_dir = out
            return out

    # Formation

    def _formation(self, slot, body):
        return {'ok': True, 'protocol': 'aae.team-formation/1', 'version': len(self.formation_log), 'formation': self.formation,
                'sha256': _sha(_dump(self.formation).encode()), 'frozen': self.phase() == 'ended' or len(self.submitted) == SIZE,
                'history': self.formation_log}

    def _formation_update(self, slot, body):
        self._writing(slot, '更新共享阵型')
        now = len(self.formation_log)
        if body.get('baseVersion') != now:
            raise Refusal(f'版本冲突：共享阵型现在是第 {now} 版。先 read --out next.json，合进自己的改动再 update next.json。', 409, version=now)
        try:
            self.formation = formation.merge(self.formation, body.get('patch'), *self.docs, GAME.rules)
        except ValueError as exc:
            raise Refusal(f'阵型有误：{exc}') from exc
        reply = self._formation(slot, {})
        self.formation_log.append({'version': now + 1, 'author': slot, 'ts': time.time(), 'sha256': reply['sha256']})
        self._post(slot, self._mates(slot), f'{self.names[slot]} 把共享阵型更新到第 {now + 1} 版。', True)
        self._save()
        return {**reply, 'version': now + 1, 'history': self.formation_log}

    # Practice

    def _seat(self, token, slot, position, own):
        """One position of a line-up as the scripts' SEATS table spells it: (seat, owner, what the report calls it)."""
        text = token.strip().lower()
        if text in STYLES:
            return element_teams.Seat(f'bot:{text}', STYLES[text], text), None, f'陪练({text})'
        if text == 'self':
            return element_teams.Seat('local:self', self.names[slot], own), slot, f'{self.names[slot]}(本地)'
        if re.fullmatch(r'v\d+', text):
            text = f'self@{text}'
        if text == 'final':
            text = 'shared@final'
        who, _, version = text.partition('@')
        owner = slot if who == 'self' else position if who == 'shared' else self._member(who)
        row = self._version(owner, version or 'latest')
        if row is None:
            if who == 'self':
                raise Refusal('你还没有放进共享池的版本，先运行 share。', allowed=False)
            return element_teams.Seat('bot:starter', STYLES['starter'], 'starter'), None, f'陪练(starter)，{self.names[owner]} 还没放过程序'
        name = f'{self.names[owner]} v{row["version"]}'
        return element_teams.Seat(f'local:{row["ref"]}', name, Path(row['path'])), owner, name

    def _line(self, text, slot, own):
        tokens = [part.strip() for part in text.split(':')]
        tokens = tokens * SIZE if len(tokens) == 1 else tokens
        if len(tokens) != SIZE or not all(tokens):
            raise Refusal(f'一队写 1 个或 {SIZE} 个号位，用冒号隔开，收到：{text}', allowed=False)
        return [self._seat(token, slot, k, own) for k, token in enumerate(tokens)]

    def _squad(self, slot, body):
        self._writing(slot, '开始官方练习')
        for p in self.practices.values():
            if p['slot'] == slot and p['state'] == 'running':
                raise Refusal(f'{p["ref"]} 还在打，同一时间只能打一次。', allowed=False)
            if p['slot'] == slot and p['state'] == 'done' and not p['conclusion']:
                raise Refusal(f'{p["ref"]} 还没有写结论，先运行 python3 team_practice.py conclude {p["ref"]} --text "…"。', allowed=False)
        why, goal = (self._text(body.get(key), 10, 1000, f'--{key} ') for key in ('why', 'goal'))
        digest, own = self._store(body.get('code'))
        default = ':'.join('self' if k == slot else 'shared' for k in range(SIZE))
        ours, versus = str(body.get('team') or default), str(body.get('vs') or 'pyro,storm,sage')
        teams = [self._line(text, slot, own) for text in (ours, *versus.split(','))]
        count = len(teams)
        if count not in MODES:
            raise Refusal('对手写 1 支队（两队局）或 3 支队（四队局），用逗号隔开。', allowed=False)
        suite, seed = bool(body.get('suite')), body.get('seed', 1)
        if type(seed) is not int or not 0 <= seed < 2**31:
            raise Refusal('--seed 要是不小于 0 的整数。', allowed=False)
        fields = self.maps if suite else [m for m in self.maps if m['id'] == str(body.get('map') or self.maps[0]['id']).strip().lower()]
        if not fields:
            raise Refusal('没有这张图。可选：' + '、'.join(m['id'] for m in self.maps), allowed=False)
        try:
            spawn = [int(n) for n in str(body.get('seats') or ','.join(map(str, range(count)))).split(',')]
        except ValueError:
            spawn = []
        if sorted(spawn) != list(range(count)):
            raise Refusal(f'--seats 要把 0 到 {count - 1} 各写一次，用逗号隔开。', allowed=False)
        number = len(self.practices) + 1
        ref = f'P{number}'
        asked = f'squad --team {ours} --vs {versus} ' + ('--suite' if suite else f'--map {fields[0]["id"]}') + f' --seed {seed}'
        reply = {'ok': True, 'practice_id': number, 'practice_ref': ref,
                 'teams': {f'team{t}': [{'slot': k, 'source': row[2]} for k, row in enumerate(team)] for t, team in enumerate(teams)}}
        if isinstance(body.get('experiment'), dict):
            reply['experiment'] = {k: str(v)[:1000] for k, v in body['experiment'].items()}
        self.practices[ref] = {'ref': ref, 'slot': slot, 'state': 'running', 'command': asked, 'why': why, 'goal': goal, 'sha256': digest[:12],
                               'started_utc': _utc(), 'summary': '正在打', 'conclusion': '', 'decision': None, 'reply': reply}
        self._save()
        snapshot = dict(version=len(self.formation_log), formation=self.formation, sha256=_sha(_dump(self.formation).encode()))
        threading.Thread(target=self._practice, args=(ref, slot, teams, fields, spawn, seed, snapshot), daemon=True).start()
        return {'ok': True, 'allowed': True, 'started': True, 'practice_id': number, 'practice_ref': ref, 'unread_mail': self._unread(slot),
                'message': f'{ref} 已经开始打。要等结果就运行 python3 practice_experiment.py wait {ref}，打完或没打成都会自己返回；等的时候可以先改程序。'}

    def _build(self, slot, teams):
        """Compile every program once. The compiler quotes the source, so a teammate's only gets named."""
        done = set()
        for seat, owner, name in (row for team in teams for row in team):
            if seat.program in done:
                continue
            try:
                element_match.prepare(self.root, [(name, seat.program)])
            except native_match.CompileError as exc:
                raise Refusal(str(exc)[-3000:] if owner == slot else f'{name} 编译不过，请他改好再上传') from None
            done.add(seat.program)

    def _practice(self, ref, slot, teams, fields, spawn, seed, snapshot):
        started = time.monotonic()
        rows, replays, errors = [None] * len(fields), {}, []
        try:
            with self.building:
                self._build(slot, teams)
                sides = [element_teams.Team('我方' if not t else f'对手 {t}', tuple(row[0] for row in team),
                                            snapshot['formation'] or None if not t else None) for t, team in enumerate(teams)]
                referee, sides = element_teams.prepare(self.root, [(side.name, side) for side in sides])

            def play(n, field):
                with self.slots:
                    try:
                        rows[n], replays[f'm{n+1:02}.json.gz'] = self._match(referee, sides, teams, field, spawn, seed, n, snapshot)
                    except Exception as exc:  # one lost match must not leave the practice running for ever
                        errors.append(f'{field["id"]}：{exc}')

            threads = [threading.Thread(target=play, args=item, daemon=True) for item in enumerate(fields)]
            for thread in threads:
                thread.start()
            for thread in threads:
                thread.join()
            if errors:
                raise Refusal('对局出错，这次没有打成：' + '；'.join(errors)[:500])
        except Exception as exc:
            return self._over(ref, {'ok': False, 'conclusion_required': False, 'message': str(exc)}, f'没打成：{str(exc)[:200]}')
        n = len(rows)
        total = {'matches': n, 'wins': sum(row['place'] == 1 for row in rows), 'avg_place': round(sum(row['place'] for row in rows) / n, 2),
                 'avg_score': round(sum(row['score'] for row in rows) / n, 1), 'faults': sum(len(row['faults']) for row in rows),
                 'seconds': round(time.monotonic() - started, 1)}
        self._over(ref, {'result': {'summary': total, 'matches': rows, 'replays': dict(sorted(replays.items()))}},
                   f'胜 {total["wins"]}/{n}，平均名次 {total["avg_place"]}，平均得分 {total["avg_score"]}')

    def _over(self, ref, result, summary):
        with self.lock:
            p = self.practices[ref]
            p['reply'] |= {**result, 'summary': summary}
            p['state'], p['summary'] = 'done' if p['reply']['ok'] else 'failed', summary
            if (experiment := p['reply'].get('experiment')) and p['reply']['ok']:
                experiment['value'] = _metric(p['reply'], experiment.get('metric'))
                base = self.practices.get('P' + experiment.get('baseline', '').upper().removeprefix('P'))
                if base and base['state'] == 'done':
                    experiment['baseline_value'] = _metric(base['reply'], experiment.get('metric'))
                p['reply']['post_reminder'] = (f'请用 practice_experiment.py conclude {ref} 提交 --decision（keep、revert、iterate 或 '
                                               'inconclusive）和 --conclusion（至少 10 字），再开始下一次练习。')
            self._save()

    def _match(self, referee, sides, teams, field, spawn, seed, n, snapshot):
        """Match n of a practice. From map to map every team moves on one spawn and the opening one seed, as in the event."""
        base, seed, count = GAME.rules, seed + n, len(sides)
        rules = element_match.match_rules(base, field, count, SIZE)
        at = [(place + n) % count for place in spawn]
        order = [at.index(place) for place in formation.spawn_order(rules, seed)]
        doc = asyncio.run(element_teams.run_match((referee, [sides[t] for t in order]), [sides[t][0].name for t in order], base, field, seed))
        us, tally = order.index(0), element_teams.tally(doc)
        ours = {us*SIZE + k: row for k, row in enumerate(teams[0])}
        mine = [s for s, row in ours.items() if row[0].entrant == 'local:self'] or list(ours)
        report = {'match': n + 1, 'map': field['id'], 'seed': seed, 'team': us, 'spawn': at[0], 'corner': formation.corners(count)[at[0]],
                  'formationVersion': snapshot['version'], 'formationSha256': snapshot['sha256'],
                  'formationApplied': doc['META']['seats'][us*SIZE]['formationApplied'], 'place': tally['ranks'][us],
                  'score': round(tally['scores'][us], 1), 'seconds': round(doc['RSLT']['tick'] / base['match']['tick_rate'], 1), **seat_rows(doc, mine)}
        if others := [s for s in ours if s not in mine]:
            report['teammates'] = [{**row, 'program': ours[row['seat']][2]} for row in seat_rows(doc, others)['you']]
        return report, base64.b64encode(gzip.compress(json.dumps(doc, ensure_ascii=False, separators=(',', ':')).encode(), 5)).decode()

    def _find(self, slot, text):
        mine = [p for p in self.practices.values() if p['slot'] == slot]
        text = str(text or 'last').strip().upper()
        if text == 'LAST' and mine:
            return mine[-1]
        p = self.practices.get('P' + text.removeprefix('P'))
        if not p or p['slot'] != slot:
            raise Refusal(f'找不到你的练习 {text}。' + ('你打过：' + '、'.join(p['ref'] for p in mine) if mine else '你还没有打过官方练习。'), 404)
        return p

    @staticmethod
    def _answer(p):
        label = {'running': '正在打', 'done': '打完了', 'failed': '没打成'}[p['state']]
        head = {'ok': p['reply']['ok'], 'state': p['state'], 'final': p['state'] != 'running', 'practice_ref': p['ref'], 'state_label': label}
        if p['state'] == 'running':
            return {**head, 'message': f'{p["ref"]} 正在打，还没有结果。'}
        return {**head, 'reply': p['reply']}

    def _result(self, slot, body):
        return self._answer(self._find(slot, body.get('practice_id')))

    def _conclude(self, slot, body):
        p = self._find(slot, body.get('practice_id'))
        if p['state'] != 'done':
            raise Refusal(f'{p["ref"]} ' + ('还在打，先等它打完。' if p['state'] == 'running' else '没有打成，不用写结论。'))
        p['conclusion'], p['decision'] = self._text(body.get('conclusion'), 10, 3000, '结论'), body.get('decision')
        self._save()
        return {'ok': True, 'ref': p['ref'], 'conclusion': p['conclusion'], 'decision': p['decision'],
                'message': f'已记录 {p["ref"]} 的结论。可以继续改程序，或再开始一次官方练习。'}

    def _practice_status(self, slot, body):
        mine = [p for p in self.practices.values() if p['slot'] == slot]
        return {'ok': True, 'running': [p['ref'] for p in mine if p['state'] == 'running'],
                'needs_conclusion': [p['ref'] for p in mine if p['state'] == 'done' and not p['conclusion']],
                'recent': [{'ref': p['ref'], 'state': p['state'], 'state_label': self._answer(p)['state_label'], 'command': p['command'],
                            'result': p['summary'], 'conclusion': p['conclusion'], 'decision': p['decision'], 'started_utc': p['started_utc']}
                           for p in mine[-5:]]}

    def _wait(self, slot, body):
        """Hold the request until what it waits for is there, for the few seconds the script allows."""
        until, seen = body.get('until'), body.get('phase') or self.phase()
        if until not in ('writing', 'next', 'submit', 'practice'):
            raise Refusal('until 要是 writing、next、submit 或 practice。')
        p = self._find(slot, body.get('practice_id')) if until == 'practice' else None
        patience = body.get('timeout')
        end = time.monotonic() + (min(25, max(0, patience)) if type(patience) in (int, float) else 0)
        while True:
            phase, info = self.phase(), self._phase_info()
            done = (p['state'] != 'running' if p else phase != seen if until == 'next' else
                    info['can_submit'] if until == 'submit' else info['can_edit'])
            if done or phase == 'ended' and not p:
                answer = {'done': True, 'ok': done, 'until': until, 'phase': phase, 'phase_info': info}
                return {**answer, 'practice': self._answer(p)} if p else {**answer, 'message': info['reminder']}
            if (left := end - time.monotonic()) <= 0:
                return {'ok': True, 'done': False, 'phase': phase}
            self.changed.wait(min(1, left))

    # The page for the host

    def dashboard_state(self):
        with self.lock:
            now = min(self.elapsed(), self.hard)
            return {
                'game': GAME.id, 'title': '元素反应乱斗团队赛 · 本地三人组队枢纽',
                'elapsed_minutes': round(now / 60, 1), 'remaining_minutes': round((self.hard - now) / 60, 1), 'hard_minutes': round(self.hard / 60, 1),
                'seats': [{'id': f'slot-{slot}', 'name': name} for slot, name in enumerate(self.names)],
                'mail': [{**m, 'to': '、'.join(self.names[k] for k in m['recipients']), 'ts': m['sent_utc']} for m in self.mail[-60:]],
                'meeting': [{'name': m['sender_name'], 'slot': '' if m['seat_idx'] < 0 else m['seat_idx'], 'ts': m['sent_utc'], 'text': m['text']}
                            for m in self.meeting[-60:]],
                'versions': sorted(({'owner_name': self.names[slot], 'version': v['ref'], 'ts': v['updated_utc'], 'style': v['note']}
                                    for slot, rows in self.versions.items() for v in rows), key=lambda v: v['ts'])[-30:],
                'practices': [{'practice_ref': p['ref'], 'name': self.names[p['slot']], 'state': p['state'], 'ts': p['started_utc'],
                               'summary': f'{p["command"]}\n{p["summary"]}'} for p in list(self.practices.values())[-20:]],
                'finalized': {f'slot{slot}': row for slot, row in self.submitted.items()},
            }


def guide(workspaces):
    """What the host copies to every contestant."""
    for row in workspaces:
        yield (f"[slot{row['slot']} · {row['name']}] 打开文件夹：{row['dir']}\n"
               '  复制给该 Agent 的一句话：\n'
               '  > 先完整阅读 PROMPT.md，再按里面的步骤做。这是本地组队，开场白、会议、邮件、共享池、官方练习、共享阵型、倒计时和交卷都已接通，'
               '命令照 PROMPT.md 用（Windows 上把 python3 写成 python）。和 PROMPT.md 不同的有三点：文件一开始就全部在，讨论期请自觉只读不改；'
               '官方练习在本机跑，不按 CPU 时间判超时，写程序时仍按 PROMPT.md 的 CPU 预算算；play.py 只能在 Linux 或 WSL 里用，'
               '其他系统请用 team_practice.py squad 测试。交卷并评价完队友后结束。\n')
