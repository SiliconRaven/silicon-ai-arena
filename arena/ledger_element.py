"""元素反应乱斗两轮正式榜、六张分榜及两位选手赛后补测的离线核对。"""
from dataclasses import dataclass
import gzip
import hashlib
import io
import json

from arena import ROOT

DATA = ROOT / 'results/ledgers/element'
DATA_HASHES = {
    'r1.jsonl.gz': 'f85c8ea1ec650966ec6e1906b8b42c23915a987c662b6454285c992fa50f5145',
    'r2.jsonl.gz': 'fe86cc944931788b28160daf31153d48d60aa504bc7713c764166f8cce00b18e',
    'helium.jsonl.gz': '43320ca2109b0eaeb78dc8bc805f19cc04f67b857828a3480433df87fc13c867',
    'opus56.jsonl.gz': '8e4156538864c943c5e7e578f468f3d31b17beaa438350d2641c9955733757bb',
    'standings.json': '47e51fb0d646fc47a854c0e1bf394ac00a114af2545898aec68da38dc50b0b90',
}
STAGES = {
    'r1': ('元素第一轮', [('r1-m', 43560)]),
    'r2': ('元素第二轮', [('r2-m', 43560), ('r2-1004-m', 35640), ('r2-1007-m', 35640)]),
    'helium': ('元素 Helium 补充（不排名）', [('helium-h', 44736)]),
    'opus56': ('元素 Claude Opus 5.6 补充（不排名）', [('opus56-o', 29016)]),
}
MAPS = {'meadow', 'ember', 'skyisles', 'frost', 'astral', 'spire'}
FIELDS = {'id', 'map', 'seed', 'seats', 'winner_seat', 'places', 'knockouts', 'scores', 'tick', 'reason'}
SIZES = (2, 4, 8)
OFFICIAL = 12
# 补测选手在对照表 players 中的下标。每次补测每局都有本人，对手取自此前的全部选手。
SUPPLEMENTS = {'helium': 12, 'opus56': 13}
# 第一季每个座位为一名选手。先将单局分保留四位小数，再累计。
POINTS = {n: {(p, k): round((100 * (n - p) + 35 * n * k) / (n - 1), 4)
              for p in range(1, n + 1) for k in range(n)} for n in SIZES}


def _checked(name):
    raw = (DATA / name).read_bytes()
    if hashlib.sha256(raw).hexdigest() != DATA_HASHES[name]:
        raise ValueError(f'元素反应乱斗 {name} 的 SHA-256 校验失败')
    return raw


def _check_match(row, match_id, newcomer, seen):
    if (set(row) != FIELDS or row['id'] != match_id or row['map'] not in MAPS
            or type(row['seed']) is not int or row['seed'] < 0
            or type(row['tick']) is not int or not 1 <= row['tick'] <= 1500
            or row['reason'] not in ('last_team', 'all_out', 'time')):
        raise ValueError(f'{match_id} 场次、地图、种子或终局信息有误')
    seats = row['seats']
    size = len(seats)
    if (size not in SIZES or any(type(i) is not int or not 0 <= i < (OFFICIAL if newcomer is None else newcomer + 1)
                                 for i in seats)
            or len(set(seats)) != size or (newcomer is not None and newcomer not in seats)):
        raise ValueError(f'{match_id} 选手或座位错误')
    fixture = row['map'], row['seed'], tuple(seats)
    if fixture in seen:
        raise ValueError(f'{match_id} 同一轮出现重复对局')
    seen.add(fixture)
    places, ko, scores = row['places'], row['knockouts'], row['scores']
    if (any(type(p) is not int for p in places) or sorted(places) != list(range(1, size + 1))
            or type(row['winner_seat']) is not int or row['winner_seat'] != places.index(1)):
        raise ValueError(f'{match_id} 胜者或名次错误')
    if (len(ko) != size or len(scores) != size or any(type(k) is not int or not 0 <= k < size for k in ko)
            or sum(ko) > size or any(type(s) not in (int, float) or s != POINTS[size][p, k]
                                     for p, k, s in zip(places, ko, scores))):
        raise ValueError(f'{match_id} 击倒或单局分数错误')


@dataclass
class _Stats:
    games: int = 0
    wins: int = 0
    knockouts: int = 0
    places: int = 0
    points: float = 0
    best: float = 0

    def add(self, place, ko, score):
        self.games += 1
        self.wins += place == 1
        self.knockouts += ko
        self.places += place
        self.points += score
        self.best = max(self.best, score)


def _table(players, formats, newcomer):
    rows = []
    for i in (range(OFFICIAL) if newcomer is None else [newcomer]):
        parts = [stats[i] for stats in formats]
        if not all(s.games for s in parts):
            raise ValueError('元素反应乱斗选手缺少分项成绩')
        games = sum(s.games for s in parts)
        wins = sum(s.wins for s in parts)
        knockouts = sum(s.knockouts for s in parts)
        # 综合榜等权平均三项未舍入的场均分，不按各项出场数加权。
        mean = sum(s.points / s.games for s in parts) / len(parts)
        rows.append(dict(id=players[i]['id'], rank=None, score=round(mean, 2), games=games, wins=wins,
                         knockouts=knockouts, average_place=round(sum(s.places for s in parts) / games, 2),
                         best_score=round(max(s.best for s in parts), 2), win_rate=f'{100 * wins / games:.2f}%',
                         knockouts_per_game=round(knockouts / games, 2)))
    if newcomer is None:
        names = {p['id']: p['name'] for p in players}
        rows.sort(key=lambda r: (-r['score'], -r['wins'], names[r['id']]))
        for rank, row in enumerate(rows, 1):
            row['rank'] = rank
    return rows


def _stage(stage, players, target):
    newcomer = SUPPLEMENTS.get(stage)
    seen = set()
    games = dict.fromkeys(SIZES, 0)
    stats = {n: [_Stats() for _ in players] for n in SIZES}
    ahead = {n: [[0] * OFFICIAL for _ in range(OFFICIAL)] for n in SIZES}
    expected_ids = (f'{prefix}{i:05d}' for prefix, total in STAGES[stage][1] for i in range(total))
    with gzip.GzipFile(fileobj=io.BytesIO(_checked(f'{stage}.jsonl.gz'))) as stream:
        for line in stream:
            row = json.loads(line)
            match_id = next(expected_ids, None)
            if match_id is None:
                raise ValueError(f'{stage} 场次过多')
            _check_match(row, match_id, newcomer, seen)
            seats, places = row['seats'], row['places']
            n = len(seats)
            games[n] += 1
            for seat, i in enumerate(seats):
                stats[n][i].add(places[seat], row['knockouts'][seat], row['scores'][seat])
                if newcomer is None:
                    for other, j in enumerate(seats):
                        if places[seat] < places[other]:
                            ahead[n][i][j] += 1
    if next(expected_ids, None) is not None or len(seen) != target['games']:
        raise ValueError(f'{stage} 场次不足或总数不符')
    for n in SIZES:
        board = target['formats'][str(n)]
        if games[n] != board['games'] or _table(players, [stats[n]], newcomer) != board['table']:
            raise ValueError(f'{stage} 的 {n} 人局复算与分榜不符')
        if newcomer is None and ahead[n] != board['ahead']:
            raise ValueError(f'{stage} 的 {n} 人局交锋数据不符')
    if _table(players, list(stats.values()), newcomer) != target['table']:
        raise ValueError(f'{stage} 复算与综合成绩不符')
    return len(seen)


def verify() -> dict[str, int]:
    reference = json.loads(_checked('standings.json'))
    return {name: _stage(stage, reference['players'], reference['stages'][stage])
            for stage, (name, _) in STAGES.items()}
