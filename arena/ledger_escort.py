"""按推车进度复算首期三队名次、并列积分、分榜和个人统计。"""
from collections import Counter, defaultdict
import gzip
import hashlib
import json

from arena import ROOT

DATA = ROOT / 'results/ledgers/escort'
DATA_HASHES = {
    'matches.jsonl.gz': '14f461af3f21493fe975344b24a8e37c489f1ef3d0904cfb4145d2a0ca7b8361',
    'standings.json': '0b3fd2e947b6e601fa367979171efa152ff9db7d62dd6b54b003aca35a7865e2',
}
POINTS = (30, 15, 0)
EPSILON = 1e-6


def _checked(name):
    data = (DATA / name).read_bytes()
    if hashlib.sha256(data).hexdigest() != DATA_HASHES[name]:
        raise ValueError(f'推车护送 {name} 的 SHA-256 校验失败。')
    return data


def _result(progress, value):
    rank = 1 + sum(p - value > EPSILON for p in progress)
    tied = sum(abs(p - value) <= EPSILON for p in progress)
    return rank, sum(POINTS[rank - 1:rank - 1 + tied]) / tied


def _table(totals, *, short=False):
    def order(name):
        team = totals[name]
        return team['points'], team[1], team[2]

    rows = []
    for name in sorted(totals, key=order, reverse=True):
        t = totals[name]
        rank = 1 + sum(order(other) > order(name) for other in totals)
        row = dict(rank=rank, team=name, points=t['points'], wins=t[1])
        if not short:
            row.update(seconds=t[2], thirds=t[3], games=t['games'],
                       avg_progress=round(t['progress'] / (1000 * t['games']), 2))
        rows.append(row)
    return rows


def verify() -> dict[str, int]:
    reference = json.loads(_checked('standings.json'))
    squads = reference['teams']
    totals = defaultdict(Counter)
    by_map = {key: defaultdict(Counter) for key in reference['maps']}
    rounds = {str(i): defaultdict(Counter) for i in range(1, 11)}
    stats = {pid: Counter() for pid in reference['players']}
    rotations = set()
    lines = gzip.decompress(_checked('matches.jsonl.gz')).splitlines()
    for i, line in enumerate(lines, 1):
        m = json.loads(line)
        mid, key, field = f'M{i:02d}', str(m['round']), m['map']
        teams = m['teams']
        if (m['id'] != mid or m['round'] != (i - 1) // 36 + 1 or key not in rounds
                or field not in by_map or teams.keys() != squads.keys() or not 1 <= m['ticks'] <= 3600):
            raise ValueError(f'推车护送 {mid} 的赛程或战队错误。')
        spawns = tuple(teams[name]['spawn'] for name in squads)
        if sorted(spawns) != [0, 1, 2] or (key, field, spawns) in rotations:
            raise ValueError(f'推车护送 {mid} 的出生位轮换错误。')
        rotations.add((key, field, spawns))
        progress = [t['progress'] for t in teams.values()]
        if any(not 0 <= p <= 100 for p in progress) or (m['ticks'] < 3600 and max(progress) != 100):
            raise ValueError(f'推车护送 {mid} 的终局进度错误。')
        for name, team in teams.items():
            value = team['progress']
            rank, points = _result(progress, value)
            if (rank != team['rank'] or points != team['points'] or (m['winner'] == name) != (rank == 1)):
                raise ValueError(f'推车护送 {mid} 的名次或积分错误。')
            for group in (totals, by_map[field], rounds[key]):
                group[name][rank] += 1
                group[name].update(games=1, points=points, progress=round(value * 1000))
            if [p['player'] for p in team['players']] != squads[name]:
                raise ValueError(f'推车护送 {mid} 的选手席位错误。')
            for player in team['players']:
                counts = stats[player['player']]
                for metric in ('kills', 'assists', 'deaths', 'steals'):
                    counts[metric] += player[metric]
                counts['damage'] += round(10 * player['damage'])

    if len(rotations) != 360:
        raise ValueError('推车护送赛程不完整。')
    for counts in stats.values():
        counts['avg_damage'] = round(counts.pop('damage') / (10 * 360), 1)
    if (_table(totals) != reference['table'] or stats != reference['player_stats']
            or {k: _table(t) for k, t in by_map.items()} != reference['by_map']
            or {k: _table(t, short=True) for k, t in rounds.items()} != reference['by_round']):
        raise ValueError('推车护送复算结果与正式榜不符。')
    return {name: sum(field == k for _, field, _ in rotations) for k, name in reference['maps'].items()}
