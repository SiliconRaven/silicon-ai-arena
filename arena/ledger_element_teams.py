"""元素反应乱斗团队赛的离线核对：逐局名次与得分、综合榜、两种规模和七张地图的分榜、两队交手及个人统计。"""
from collections import Counter, defaultdict
import gzip
import hashlib
import io
from itertools import combinations
import json

from arena import ROOT

DATA = ROOT / 'results/ledgers/element-teams'
DATA_HASHES = {
    'league.jsonl.gz': 'b1d2adce8ad0286042bdba5f670f94230c7f96589acaa983aa5c8ef196e499eb',
    'final.jsonl.gz': '1d4dd4b94b2937c33b018e5bcd1bb217f248965bd878c1e41136b75c6314f6b4',
    'standings.json': '5d876124208d80146870458c6191ca17326ea162989f5c26d64b1c4be5c99622',
}
# 每个赛段的名称、参赛队在对照表 teams 中的下标，以及每组对手在每张地图上打几局（按同场队数）。
STAGES = {
    'league': ('元素团队赛循环赛', (0, 1, 2, 3), {2: 20, 4: 40}),
    'final': ('元素团队赛决赛', (4, 5), {2: 20}),
}
SIZE = 3
FIELDS = {'id', 'map', 'seed', 'teams', 'corners', 'winner_side', 'places', 'knockouts', 'scores', 'players', 'tick', 'reason'}
STATS = ('kills', 'damage', 'taken', 'self_damage', 'team_damage', 'alive')
# 名次分加全队击倒分，单局分保留四位小数再累计。
POINTS = {n: {(p, k): round((100 * (n - p) + 35 * n * k / SIZE) / (n - 1), 4)
              for p in range(1, n + 1) for k in range((n - 1) * SIZE + 1)} for n in (2, 4)}


def _checked(name):
    raw = (DATA / name).read_bytes()
    if hashlib.sha256(raw).hexdigest() != DATA_HASHES[name]:
        raise ValueError(f'元素反应乱斗团队赛 {name} 的 SHA-256 校验失败')
    return raw


def _check_match(row, match_id, maps, entrants, seen):
    if (set(row) != FIELDS or row['id'] != match_id or row['map'] not in maps
            or type(row['seed']) is not int or row['seed'] < 0
            or type(row['tick']) is not int or not 1 <= row['tick'] <= 1500
            or row['reason'] not in ('last_team', 'all_out', 'time')):
        raise ValueError(f'{match_id} 场次、地图、种子或终局信息有误')
    teams, corners = row['teams'], row['corners']
    n = len(teams)
    if (n not in POINTS or any(type(t) is not int or t not in entrants for t in teams) or len(set(teams)) != n
            or sorted(corners) != list(range(n))):
        raise ValueError(f'{match_id} 队伍或出生角错误')
    fixture = row['map'], row['seed'], tuple(teams), tuple(corners)
    if fixture in seen:
        raise ValueError(f'{match_id} 同一赛段出现重复对局')
    seen.add(fixture)
    places, ko, scores = row['places'], row['knockouts'], row['scores']
    if (any(type(p) is not int for p in places) or sorted(places) != list(range(1, n + 1))
            or row['winner_side'] != places.index(1)):
        raise ValueError(f'{match_id} 胜者或名次错误')
    players = row['players']
    if (len(players) != n * SIZE or any(set(p) != set(STATS) or any(type(p[k]) is not int or p[k] < 0 for k in STATS)
                                        or p['alive'] > 1 for p in players)):
        raise ValueError(f'{match_id} 个人数据错误')
    if ko != [sum(p['kills'] for p in players[i * SIZE:(i + 1) * SIZE]) for i in range(n)]:
        raise ValueError(f'{match_id} 全队击倒与个人击倒不符')
    if scores != [POINTS[n].get(pair) for pair in zip(places, ko)]:
        raise ValueError(f'{match_id} 单局分数错误')


def _table(teams, entrants, formats):
    """每种规模先算场均分，再等权平均，不按局数加权。"""
    rows = []
    for t in entrants:
        parts = [stats[t] for stats in formats.values()]
        games = sum(s['games'] for s in parts)
        wins = sum(s['wins'] for s in parts)
        rows.append(dict(id=teams[t]['id'], score=round(sum(s['points'] / s['games'] for s in parts) / len(parts), 2),
                         games=games, wins=wins, win_rate=f'{100 * wins / games:.2f}%',
                         knockouts=sum(s['knockouts'] for s in parts)))
    names = {t['id']: t['name'] for t in teams}
    rows.sort(key=lambda r: (-r['score'], -r['wins'], names[r['id']]))
    return [dict(rank=rank, **row) for rank, row in enumerate(rows, 1)]


def _members(teams, entrants, stats, games):
    rows = []
    for t in entrants:
        for slot, member in enumerate(teams[t]['members']):
            s = stats[t, slot]
            rows.append(dict(team=teams[t]['id'], player=member['id'], games=games[t], knockouts=s['kills'],
                             **{key: round(s[key] / games[t], 1) for key in STATS[1:-1]},
                             survived=f"{100 * s['alive'] / games[t]:.2f}%"))
    return rows


def recalculate(stage, reference):
    """逐局检查一个赛段，返回它的全部榜单和各规模局数。"""
    _, entrants, meetings = STAGES[stage]
    teams, maps = reference['teams'], reference['maps']
    total = len(maps) * sum(len(list(combinations(entrants, n))) * times for n, times in meetings.items())
    seen, played = set(), Counter()
    formats = {n: defaultdict(Counter) for n in meetings}
    by_map = {field: {n: defaultdict(Counter) for n in meetings} for field in maps}
    duels = defaultdict(Counter)
    members, games = defaultdict(Counter), Counter()
    expected_ids = (f'{stage}-m{i:05d}' for i in range(total))
    with gzip.GzipFile(fileobj=io.BytesIO(_checked(f'{stage}.jsonl.gz'))) as stream:
        for line in stream:
            row = json.loads(line)
            match_id = next(expected_ids, None)
            if match_id is None:
                raise ValueError(f'{stage} 场次过多')
            _check_match(row, match_id, maps, entrants, seen)
            n = len(row['teams'])
            played[row['map'], tuple(sorted(row['teams']))] += 1
            for side, t in enumerate(row['teams']):
                counts = dict(games=1, wins=row['places'][side] == 1, knockouts=row['knockouts'][side],
                              points=row['scores'][side])
                formats[n][t].update(counts)
                by_map[row['map']][n][t].update(counts)
                games[t] += 1
                for slot in range(SIZE):
                    members[t, slot].update(row['players'][side * SIZE + slot])
            if n == 2:
                duels[tuple(sorted(row['teams']))][row['teams'][row['winner_side']]] += 1
    if (len(seen) != total or played != {(field, group): times for field in maps for n, times in meetings.items()
                                         for group in combinations(entrants, n)}):
        raise ValueError(f'{stage} 场次不足或赛程不均衡')
    return dict(
        games=total,
        table=_table(teams, entrants, formats),
        formats={str(n): dict(games=sum(s['games'] for s in stats.values()) // n, table=_table(teams, entrants, {n: stats}))
                 for n, stats in formats.items()},
        by_map={field: _table(teams, entrants, stats) for field, stats in by_map.items()},
        duels=[{teams[t]['id']: duels[pair][t] for t in pair} for pair in combinations(entrants, 2)],
        players=_members(teams, entrants, members, games),
    )


def verify() -> dict[str, int]:
    reference = json.loads(_checked('standings.json'))
    counts = {}
    for stage, (name, _, _) in STAGES.items():
        if recalculate(stage, reference) != reference['stages'][stage]:
            raise ValueError(f'{name}复算与成绩榜不符')
        counts.update({f'{name} · {"v".join([str(SIZE)] * int(n))}': board['games']
                       for n, board in reference['stages'][stage]['formats'].items()})
    return counts
