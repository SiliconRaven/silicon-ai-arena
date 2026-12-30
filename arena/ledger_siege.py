"""基地攻防第一期的离线核对：270 局赛程、每局比分、总榜、三张地图的分榜和两两交手。"""
from collections import defaultdict
from fractions import Fraction
import gzip
import hashlib
import io
from itertools import combinations
import json

from arena import ROOT

DATA = ROOT / 'results/ledgers/siege'
DATA_HASHES = {
    'matches.jsonl.gz': '5f51b25f5efa146deabd0ec878f03dc4a7f17b92d59260ab0bd1aaacdb44ecb2',
    'standings.json': 'e5a40ff9920a8b68aa38fb2f25eadc676824cb0c074924b3216567852ab5d428',
}
FIELDS = {'id', 'map', 'seed', 'defender', 'attacker', 'defense', 'attack', 'reason', 'tick', 'core_hp',
          'defense_spent', 'attack_spent', 'missed_turns', 'faults', 'earlier'}
CORE_HP, MONEY, TICKS, FIRST_SEED = 8400, 8100, 2700, 1000


def _checked(name):
    raw = (DATA / name).read_bytes()
    if hashlib.sha256(raw).hexdigest() != DATA_HASHES[name]:
        raise ValueError(f'基地攻防 {name} 的 SHA-256 校验失败')
    return raw


def _milli(score):
    """比分最多三位小数，按千分之一分累计。"""
    value = round(score * 1000) if type(score) in (int, float) else -1
    if not 0 <= value <= 100_000 or value / 1000 != score:
        raise ValueError('比分超出范围或精度')
    return value


def _check_match(row, fixture):
    """赛程固定：每对选手在每张图上打两局，第二局换边，同一组两局用同一个种子。"""
    if set(row) != FIELDS or {k: row[k] for k in fixture} != fixture:
        raise ValueError(f"{fixture['id']} 场次、地图、种子或攻守双方有误")
    attack, defense = _milli(row['attack']), _milli(row['defense'])
    counts = [row[k] for k in ('tick', 'core_hp', 'defense_spent', 'attack_spent', 'faults')] + row['missed_turns']
    if (attack + defense != 100_000 or any(type(n) is not int or n < 0 for n in counts) or len(row['missed_turns']) != 2
            or max(row['defense_spent'], row['attack_spent']) > MONEY
            or any(set(e) != {'attack', 'missed_turns'} or not 0 <= _milli(e['attack']) for e in row['earlier'])):
        raise ValueError(f"{row['id']} 比分或用钱有误")
    if row['reason'] == 'breach':
        # 打穿主堡的一局可以从剩下的钱和时间算出比分。
        exact = 70 + Fraction(15 * (MONEY - row['attack_spent']), MONEY) + Fraction(15 * (TICKS - row['tick']), TICKS)
        ok = row['core_hp'] == 0 and 0 < row['tick'] <= TICKS and abs(Fraction(attack, 1000) - exact) <= Fraction(1, 1000)
    else:
        # 没打穿时，除了主堡掉血，还有摧毁建筑的分，最多是主堡剩血比例的 10 分。
        left = Fraction(row['core_hp'], CORE_HP)
        low = 70 * (1 - left)
        ok = (row['reason'] == 'time' and row['tick'] == TICKS and 0 < left <= 1
              and low - Fraction(1, 1000) <= Fraction(attack, 1000) <= low + 10 * left + Fraction(1, 1000))
    if not ok:
        raise ValueError(f"{row['id']} 比分与终局情况不符")


def _table(players, rows):
    """总分 = 进攻均分和防守均分的平均。全程用分数累计，最后保留两位小数，同分并列。"""
    attack, defense = defaultdict(list), defaultdict(list)
    for row in rows:
        attack[row['attacker']].append(row)
        defense[row['defender']].append(row)
    table = []
    for player in players:
        mine, held = attack[player], defense[player]
        a = Fraction(sum(_milli(r['attack']) for r in mine), 10 * len(mine))
        d = Fraction(sum(_milli(r['defense']) for r in held), 10 * len(held))
        table.append(dict(id=player, score=round((a + d) / 2) / 100, attack=round(a) / 100, defense=round(d) / 100,
                          games=len(mine) + len(held), breaches=sum(r['reason'] == 'breach' for r in mine),
                          holds=sum(r['reason'] == 'time' for r in held)))
    table.sort(key=lambda r: -r['score'])
    return [dict(rank=1 + sum(other['score'] > row['score'] for other in table), **row) for row in table]


def recalculate(rows, reference):
    players, maps = [p['id'] for p in reference['players']], reference['maps']
    expected = (dict(id=f'p{pair:03d}-{half}', map=field, seed=FIRST_SEED + pair, defender=sides[half], attacker=sides[1 - half])
                for pair, (sides, field) in enumerate((s, m) for s in combinations(players, 2) for m in maps)
                for half in (0, 1))
    rows = list(rows)
    if len(rows) != len(players) * (len(players) - 1) * len(maps):
        raise ValueError('基地攻防场次过多或不足')
    for row, fixture in zip(rows, expected):
        _check_match(row, fixture)
    duels = defaultdict(int)
    for row in rows:
        duels[row['attacker'], row['defender']] += _milli(row['attack'])
    return dict(
        games=len(rows),
        table=_table(players, rows),
        by_map={field: _table(players, [r for r in rows if r['map'] == field]) for field in maps},
        # attack[i][j]：选手 i 进攻选手 j，三张地图的平均进攻分。
        attack=[[None if a == b else round(Fraction(duels[a, b], 10 * len(maps))) / 100 for b in players] for a in players],
    )


def verify() -> dict[str, int]:
    reference = json.loads(_checked('standings.json'))
    with gzip.GzipFile(fileobj=io.BytesIO(_checked('matches.jsonl.gz'))) as stream:
        board = recalculate((json.loads(line) for line in stream), reference)
    if board != {k: reference[k] for k in board}:
        raise ValueError('基地攻防复算与成绩榜不符')
    return {'基地攻防第一期': board['games']}
