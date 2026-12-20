"""按首期最终逐局赛果复算机器人小队五档成绩和等权总榜。"""
from collections import Counter
import gzip
import hashlib
import json

from arena import ROOT

DATA = ROOT / 'results/ledgers/dungeon'
DATA_HASHES = {
    'matches.jsonl.gz': 'a48ca9000e95f4cb1d24981e980078b02f7221a9ae095b796f0d08dd949026b4',
    'standings.json': '9ec865e1b12c1c40b0de4bfd55939fe74772b150de30204ee1f7d2b4eb747bb9',
}
# 人数 -> (地图数，每张图的对阵组数)。同组各队轮换全部座位。
SCHEDULE = {2: (100, 5), 4: (85, 3), 6: (85, 2), 8: (60, 2), 10: (100, 1)}


def _checked(name):
    data = (DATA / name).read_bytes()
    if hashlib.sha256(data).hexdigest() != DATA_HASHES[name]:
        raise ValueError(f'机器人小队 {name} 的 SHA-256 校验失败。')
    return data


def _schedule():
    for n, (maps, groups) in SCHEDULE.items():
        for index in range(maps):
            for group in range(groups):
                for rotation in range(n):
                    yield n, index, group, rotation


def _table(totals, sizes):
    rows = []
    for player in totals[sizes[0]]:
        games = wins = 0
        placement = combat = 0
        for n in sizes:
            count = totals[n][player]
            maps, groups = SCHEDULE[n]
            if count['games'] != maps * groups * n * n // len(totals[n]):
                raise ValueError('机器人小队各队出场数不均。')
            games += count['games']
            wins += count['wins']
            # Accumulate from integer inputs. The rounded per-match scores are display values.
            placement += 100 * count['below'] / ((n - 1) * count['games'])
            combat += n * count['kill_points'] / ((n - 1) * count['games'])
        placement /= len(sizes)
        combat /= len(sizes)
        rows.append(dict(player=player, games=games, wins=wins, rank_score=round(placement, 2),
                         kill_score=round(combat, 2), score=placement + combat))
    rows.sort(key=lambda r: -r['score'])
    for rank, row in enumerate(rows, 1):
        row.update(rank=rank, score=round(row['score'], 2))
    return rows


def verify() -> dict[str, int]:
    reference = json.loads(_checked('standings.json'))
    players = reference['players']
    totals = {n: {p: Counter() for p in players} for n in SCHEDULE}
    counts = Counter()
    reruns = 0
    lines = gzip.decompress(_checked('matches.jsonl.gz')).splitlines()
    if len(lines) != 5000:
        raise ValueError('机器人小队赛程不完整。')
    for line, (n, index, group, rot) in zip(lines, _schedule(), strict=True):
        row = json.loads(line)
        mid = f'{n}p-{index:03d}-{group:02d}-{rot}'
        seats, ranks, kills = row['seats'], row['ranks'], row['kill_points']
        if (row['id'] != mid or (row['map'], row['group'], row['rotation']) != (index, group, rot)
                or len(seats) != n or len(set(seats)) != n or not set(seats) <= players.keys()
                or sorted(ranks) != list(range(1, n + 1)) or row['winner'] != seats[ranks.index(1)]
                or type(row['rerun']) is not bool or len(kills) != n
                or any(type(k) is not int or k < 0 for k in kills)):
            raise ValueError(f'机器人小队 {mid} 的赛程、席位或名次错误。')
        if rot == 0:
            initial = seats
        if seats != initial[rot:] + initial[:rot]:
            raise ValueError(f'机器人小队 {mid} 的座位轮换错误。')
        if (row['raw_scores'] != [10 * (n - r) + k for r, k in zip(ranks, kills)]
                or row['scores'] != [round((100 * (n - r) + n * k) / (n - 1), 2) for r, k in zip(ranks, kills)]):
            raise ValueError(f'机器人小队 {mid} 的原始分或换算分错误。')
        counts[n] += 1
        reruns += row['rerun']
        for player, rank, points in zip(seats, ranks, kills):
            totals[n][player].update(games=1, wins=int(rank == 1), below=n - rank, kill_points=points)

    by_size = {str(n): _table(totals, [n]) for n in SCHEDULE}
    if (reruns != 666 or by_size != reference['by_size']
            or _table(totals, list(SCHEDULE)) != reference['table']):
        raise ValueError('机器人小队复算结果与正式榜不符。')
    return {f'{n} 人局': counts[n] for n in SCHEDULE}
