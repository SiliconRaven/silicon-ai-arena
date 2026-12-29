"""Escort Q1/A1 relay. Replay uses the native wire validator for all twelve seats."""
import json
from pathlib import Path
import tempfile

from arena import ROOT, audit, escort_match as escort
from arena.audit import check


def meta(game, map_id, spawns, seats, names):
    return dict(map=map_id, spawns=list(spawns), seats=seats, names=names, scoring=game.rules,
                rules=audit.sha((game.root / 'game/rules.json').read_bytes()),
                maps=audit.sha((game.root / 'game/maps.json').read_bytes()))


class Recorder:
    def __init__(self, game, referee, seed, map_id, spawns, seats, names):
        self.trace = audit.begin(game.id, seed, audit.sha(referee.read_bytes()),
                                 meta(game, map_id, spawns, seats, names))
        self.hashes, self.actions = [], []

    def append(self, pid, packet, response):
        check(pid, len(self.actions), 'escort pid')
        self.hashes.append(audit.sha(packet + b'\n') if packet is not None else None)
        self.actions.append(response.decode('ascii'))
        if len(self.actions) == 12:
            audit.record(self.trace, self.hashes, self.actions)
            self.hashes, self.actions = [], []

    def finish(self, result, settlement):
        if self.actions:
            raise ValueError('护送决策不完整')
        self.trace['result'] = result
        self.trace['settlement'] = settlement
        return self.trace


class Playback:
    def __init__(self, steps, seats):
        self.steps, self.seats = steps, seats
        self.calls = 0

    def reply(self, pid, packet):
        turn, seat = divmod(self.calls, 12)
        where = f'turn={turn} seat={seat}'
        check(pid, seat, where)
        if turn >= len(self.steps):
            raise ValueError(where + ' done 不一致')
        step = self.steps[turn]
        if seat == 0:
            audit.inputs_at(step, turn, 12)
        # Built-in policies run inside the referee during recording and receive no wire packet.
        builtin = self.seats[seat]['entrant'].startswith('bot:')
        expected = None if builtin else audit.sha(packet + b'\n')
        check(step['obsSha256'][seat], expected, where + ' obsSha256')
        line = step['inputs'][seat]
        if (not isinstance(line, str) or not line.startswith('A1 ') or len(line) > 1024
                or not line.isascii() or not line.isprintable() or (builtin and not line.endswith(' 0'))):
            raise ValueError(where + ' A1 动作无效')
        self.calls += 1
        return line.encode('ascii')


async def verify(game, doc, seed, allow_different):
    trace, seats = doc['AUDIT'], doc['seats']
    names = [t['name'] for t in doc['teams']]
    map_id, spawns = doc['map']['id'], doc['seat_map']
    if (map_id not in {m['id'] for m in escort.load_maps(game.root)}
            or tuple(spawns) not in escort.PERMS_6 or len(seats) != 12 or len(names) != 3):
        raise ValueError('护送地图或席位无效')
    for i, seat in enumerate(seats):
        check(seat['seat'], i, 'seats.seat')
        check(seat['team'], i // 4, 'seats.team')
    check(doc['seed'], seed, 'seed')
    check(trace['metaSha256'], audit.digest(meta(game, map_id, spawns, seats, names)), 'escort META')
    referee = escort.build_referee(game.root, ROOT / 'output/cache/escort')
    audit.identity(trace, audit.sha(referee.read_bytes()), allow_different)
    tape = Playback(trace['steps'], seats)
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / 'match.json'
        result = await escort._run_one_async(referee, {}, ['starter'] * 12, names, map_id, tuple(spawns),
                                              seed, path, game.root, playback=tape)
        check(tape.calls, len(tape.steps)*12, 'escort done')
        escort._attach_replay_seats(path, seats, names)
        actual = json.loads(path.read_bytes())
    frames = actual.pop('frames')
    check(doc['frames'][0], frames[0], 'frames[0]')
    check(len(doc['frames']), len(frames), 'frames 长度')
    for turn, frame in enumerate(frames[1:]):
        audit.transition(doc, turn, frame, turn == len(frames)-2)
    check({k: v for k, v in doc.items() if k not in ('frames', 'AUDIT')}, actual, 'escort')
    check(trace['result'], result, 'escort result')
    return escort.tally(result, game.rules)
