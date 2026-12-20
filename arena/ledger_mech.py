"""按首期双机联赛正式计分规则复算 8,448 局。不运行参赛程序。"""
import gzip
import hashlib
import json
import math
from collections import Counter
from itertools import combinations

from arena import ROOT

DATA = ROOT / 'results/ledgers/mech'
DATA_HASHES = {
    'team1.jsonl.gz': 'a38bd11e9e3487f88a3fa3440f8f8a43ea568314b382dc3b5073987e70e4b85a',
    'team2.jsonl.gz': '4712a94669996d50749657b368def084ff9da14ede0dbf8601f7a012db9bf081',
    'solo.jsonl.gz': '9ae75efcbfcb2fb08eb715ab943002bfc0bb8f0aa2b49077b33a9bcda983c1ef',
    'standings.json': 'e5f33b0be2459f5f2b6b65b75275b8373d16f061f71454be040340ef4d3961f4',
}
# 赛段、名称、正式局数、替换重赛局数、个人综合榜权重
STAGES = (
    ('team1', '机甲团体赛第一轮', 1344, 151, 1),
    ('team2', '机甲团体赛第二轮', 1344, 175, 1),
    ('solo', '机甲单人双机赛', 5760, 809, 2),
)
FIELDS = {'id', 'map', 'seed', 'lanes', 'seats', 'winner', 'points', 'team_hp', 'rerun'}


def _checked(name):
    raw = (DATA / name).read_bytes()
    if hashlib.sha256(raw).hexdigest() != DATA_HASHES[name]:
        raise ValueError(f'机甲 {name} 的 SHA-256 校验失败')
    return raw


def _stage(stage, games, reruns, maps, official):
    rows = [json.loads(line) for line in gzip.decompress(_checked(stage + '.jsonl.gz')).splitlines()]
    if len(rows) != games or sum(row['rerun'] is True for row in rows) != reruns:
        raise ValueError(f'{stage} 计分局数或重赛局数不符')
    # 以平行对位的两个公开席位为队伍标识。交叉对位只交换右方两个程序的位置。
    teams = [tuple(row['seats']) for row in official]
    remaining = {frozenset(pair) for pair in combinations(teams, 2)}
    totals = {team: Counter() for team in teams}
    versus = Counter()
    for start in range(0, games, 48):
        first = rows[start]['seats']
        a, b = tuple(first[:2]), tuple(first[2:])
        pair = frozenset((a, b))
        if pair not in remaining or a == b:
            raise ValueError(f'{stage} 对阵重复或参赛席位不符')
        remaining.remove(pair)
        seen_maps = set()
        for index in range(12):
            offset = start + index * 4
            seed = rows[offset]['seed']
            if type(seed) is not int or seed < 0:
                raise ValueError(f'{stage} 种子无效')
            field = maps[seed % 12]
            seen_maps.add(field)
            for i, variant in enumerate(('a', 'ax', 'b', 'bx')):
                row = rows[offset + i]
                mid = f'{stage}-S{start // 48 + 1:02d}-{index + 1}{variant}'
                left, right = (a, b) if variant.startswith('a') else (b, a)
                crossed = variant.endswith('x')
                seats = left + (right[::-1] if crossed else right)
                if (set(row) != FIELDS or row['id'] != mid or type(row['rerun']) is not bool
                        or row['seed'] != seed or row['map'] != field or tuple(row['seats']) != seats
                        or row['lanes'] != ('crossed' if crossed else 'parallel')):
                    raise ValueError(f'{mid} 场次、地图或对位不符')
                winner = row['winner']
                if winner is not None and (type(winner) is not int or winner not in (0, 1)):
                    raise ValueError(f'{mid} 胜方无效')
                points = {0: [10, 0], 1: [0, 10], None: [5, 5]}[winner]
                hp = row['team_hp']
                if (row['points'] != points or len(hp) != 2 or
                        not all(type(v) in (float, int) and math.isfinite(v) and v >= 0 for v in hp)):
                    raise ValueError(f'{mid} 积分或血量无效')
                for side, (team, opponent) in enumerate(((left, right), (right, left))):
                    total = totals[team]
                    total['games'] += 1
                    total['draws' if winner is None else 'wins' if winner == side else 'losses'] += 1
                    total['points'] += points[side]
                    total['hp_diff'] += hp[side] - hp[1 - side]
                    versus[team, opponent] += points[side]
        if len(seen_maps) != 12:
            raise ValueError(f'{stage} 对阵地图不完整')
    if remaining:
        raise ValueError(f'{stage} 缺少对阵')

    table = []
    for team, t in totals.items():
        table.append(dict(seats=list(team), games=t['games'], wins=t['wins'], draws=t['draws'], losses=t['losses'],
                          points=t['points'], rate=round(t['points'] / (10 * t['games']), 6),
                          hp_diff=round(t['hp_diff'], 4),
                          versus=[None if team == other else versus[team, other] for other in teams]))
    table.sort(key=lambda t: (-t['rate'], -t['hp_diff']))
    for rank, row in enumerate(table, 1):
        row['rank'] = rank
    if table != official:
        raise ValueError(f'{stage} 复算结果与正式分榜或交手积分不符')
    return table


def verify() -> dict[str, int]:
    """按正式赛段顺序返回有效局数。综合榜只加权，不能再算一遍局数。"""
    official = json.loads(_checked('standings.json'))
    rates = {player: [] for player in official['players']}
    if len(rates) != 16 or len(official['maps']) != 12 or official['rules_version'] != 'me-0.11':
        raise ValueError('机甲名单、地图或规则版本不符')
    counts = {}
    weights = []
    for stage, name, games, reruns, weight in STAGES:
        target = official['stages'][stage]
        if (target['games'], target['reruns'], target['weight']) != (games, reruns, weight):
            raise ValueError(f'{name} 局数或权重不符')
        table = _stage(stage, games, reruns, official['maps'], target['table'])
        for row in table:
            # 单人赛的两个程序属于同一个人，只记一次该赛段的得分率。
            for player in {seat.rsplit('-', 1)[0] for seat in row['seats']}:
                rates[player].append(row['rate'])
        counts[name] = games
        weights.append(weight)
    overall = []
    for player, values in rates.items():
        if len(values) != len(weights):
            raise ValueError('机甲选手出战赛段不全')
        score = sum(w * v for w, v in zip(weights, values)) / sum(weights)
        overall.append(dict(player=player, rates=values, weighted_rate=round(score, 6)))
    overall.sort(key=lambda row: -row['weighted_rate'])
    for rank, row in enumerate(overall, 1):
        row['rank'] = rank
    if overall != official['overall']:
        raise ValueError('复算结果与机甲个人综合榜不符')
    return counts
