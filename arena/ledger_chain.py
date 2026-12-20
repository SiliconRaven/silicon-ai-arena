"""Recalculate the seven published Chain Arena boards without running a match."""
import gzip
import io
import json
from functools import lru_cache

from arena import ROOT, verify_chain

DATA = ROOT / 'results/ledgers/chain'
INDEX_SHA256 = '9abb3351688ebfc1d82cd7c51a572a6e51a70ed7e91e2f5fb8fb4adef7ef2ecc'
STAGES = {
    'ep1-h1': '第一期上半场',
    'ep1-h2': '第一期下半场',
    'extra10-h1': '番外十人上半场',
    'extra10-h2': '番外十人下半场',
    'extra12-h1': '番外十二人上半场',
    'extra12-h2': '番外十二人下半场',
    'challenge': '跨届挑战',
}


@lru_cache(maxsize=512)
def _kill_bounds(points, kills):
    """Points in finish order, in sixths. A tie averages the tied places."""
    possibilities = []
    # Each of the three gaps either separates places or joins a tied group.
    for mask in range(8):
        first = 0
        base = []
        for last in range(4):
            if mask & (1 << last):
                continue
            # The ordinary placement awards are 6, 4, 2 and 0 sixths.
            base.extend([6 - first - last] * (last - first + 1))
            first = last + 1
        extra = [score - place for score, place in zip(points, base)]
        if all(n in (0, 3, 6, 9) for n in extra) and sum(extra) == 3 * kills:
            possibilities.append([n // 3 for n in extra])
    if not possibilities:
        raise ValueError('链球得分、名次与全场击杀数不符')
    return tuple((min(values), max(values)) for values in zip(*possibilities))


def _load(stage, index):
    if stage == 'ep1-h2':
        # Use the existing scorebook and pinned digests, never a second copy.
        data = {name: verify_chain.checked(verify_chain.DATA / name, digest)
                for name, digest in verify_chain.DATA_HASHES.items()}
        return json.loads(data['standings.json']), data['matches.jsonl.gz']
    board = index['standings'][stage]
    return board, verify_chain.checked(DATA / f'{stage}.jsonl.gz', board['sha256'])


def _recalculate(stage, board, compressed, expected_kills, ten_player):
    teams = sorted(board['table'], key=lambda row: row['team_idx'])
    table = [dict(team_idx=i, name=t['name'], games=0, wins=0, score=0.0, faults=0)
             for i, t in enumerate(teams)]
    totals = [[0, 0] for _ in teams]
    seen = set()
    reused = 0
    with gzip.GzipFile(fileobj=io.BytesIO(compressed)) as stream:
        for line in stream:
            row = json.loads(line)
            mid = row['id']
            seats, ranks = row['seats'], row['ranks']
            if mid in seen or sorted(ranks) != [0, 1, 2, 3] or len(set(seats)) != 4 or len(seats) != 4:
                raise ValueError(f'{stage} 场次或座位错误 {mid}')
            seen.add(mid)
            if stage.startswith('extra'):
                # The replacement MiniMax bot can produce identical scores with the same ID.
                key = (stage[-2:], mid, tuple(teams[i]['program_id'] for i in seats))
                if stage.startswith('extra10'):
                    ten_player[key] = row
                elif key in ten_player:
                    if ten_player[key] != row:
                        raise ValueError(f'{stage} 复用场次不一致 {mid}')
                    reused += 1

            points = tuple(round(row['scores'][s] * 6) for s in ranks)
            # The older H2 projection omits kills. Four placement scores sum to 2.
            kills = row['kills'] if stage != 'ep1-h2' else round((sum(row['scores']) - 2) * 2)
            bounds = _kill_bounds(points, kills)
            for place, seat in enumerate(ranks):
                i = seats[seat]
                result = table[i]
                result['games'] += 1
                result['wins'] += seat == row['winner']
                result['score'] += row['scores'][seat]
                result['faults'] += row['faults'][seat]
                totals[i][0] += bounds[place][0]
                totals[i][1] += bounds[place][1]

    if reused != {'extra12-h1': 6720, 'extra12-h2': 4032}.get(stage, 0):
        raise ValueError(f'{stage} 复用场数不符')
    if totals != expected_kills:
        raise ValueError(f'{stage} 总击杀区间不符')
    for t in table:
        t['avg_score'] = round(t['score'] / t['games'], 4)
        t['win_rate'] = round(t['wins'] / t['games'], 4)
        t['score'] = round(t['score'], 4)
    table.sort(key=lambda t: (-t['avg_score'], -t['wins'], t['name']))
    for rank, (got, expected) in enumerate(zip(table, board['table'], strict=True), 1):
        got['rank'] = rank
        if any(value != expected[key] for key, value in got.items()):
            raise ValueError(f"{stage} 第 {rank} 名的复算结果与正式榜不符")
    if (board['scorer'] != 'fair-share@1.0' or len(seen) != board['matches_completed']
            or sum(t['faults'] for t in table) != board['total_faults']):
        raise ValueError(f'{stage} 计分规则、场数或异常次数不符')
    return len(seen)


def verify() -> dict[str, int]:
    """Return each board's count. Reused games contribute once to each relevant board."""
    index = json.loads(verify_chain.checked(DATA / 'index.json', INDEX_SHA256))
    counts = {}
    ten_player = {}
    for stage, name in STAGES.items():
        board, compressed = _load(stage, index)
        counts[name] = _recalculate(stage, board, compressed, index['kills_by_team'][stage], ten_player)
    return counts
