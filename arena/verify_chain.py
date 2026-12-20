"""离线复算链球第一期下半场。仅 --match 会编译、运行本地可信程序。"""
import argparse
import asyncio
import gzip
import hashlib
import io
import json
import os
from pathlib import Path
import re
import sys
import tempfile

from arena import ROOT

DATA = ROOT / 'results/chain-h2'
GAME = ROOT / 'games/ai-chain'
MATCHES = 58240
DATA_HASHES = {
    'players.json': '8a3a53831c71a228bb852a364db2c793447d161fc7b11d17b9d774816d50e1e4',
    'standings.json': '0c1a0111f2f229924498221ed0685b438c22aa57e53a4517e740f57fd0342dfa',
    'matches.jsonl.gz': '6e52409fc269cf3b5eabd26095c5cd6d103ac24de370e58c2f079a5f5015b440',
}
# The public referee, rules and maps used for local rematches.
GAME_HASHES = {
    'game/maps.json': 'e25f87c1970f4bdc448b38f4b57385e530a6b35e38867f927348fb39d6abf530',
    'rules.json': 'c6a02dd35fe8968fe33be044d8de195a227fd86ad7f43b21a731370df5cff8d1',
    'native/referee.cpp': 'f8cd962110c78b8c21ec15c2230ddacb96075fdf520691385ac558d2f0e1a1ef',
    'native/include/engine.hpp': '8e5f9d1da48528cf250530a46149196372540ac6b44b9dbc3fbccad7364953f1',
    'native/include/json.hpp': 'b089abd27d37ddd82a6066efc7e36bdf95e863cce04967dcecc5435d6cc9fdf9',
}


def checked(path, expected):
    data = path.read_bytes()
    if hashlib.sha256(data).hexdigest() != expected:
        raise ValueError(f'SHA-256 校验失败 {path.name}，请检查仓库文件是否完整。')
    return data


def source(player):
    return checked(GAME / 'entrants' / player['id'] / 'bot.cpp', player['public_sha256'])


def verify(match_id=None):
    if match_id is not None and not (re.fullmatch(r'm[0-9]{5}', match_id) and int(match_id[1:]) < MATCHES):
        raise ValueError('场次编号应为 m00000 至 m58239，例如 m00001。')
    data = {name: checked(DATA / name, digest) for name, digest in DATA_HASHES.items()}
    players = json.loads(data['players.json'])
    table = []
    for i, player in enumerate(players):
        if player['team_idx'] != i:
            raise ValueError('交卷名单顺序错误。')
        source(player)
        table.append(dict(team_idx=i, name=player['name'], games=0, wins=0, score=0.0, faults=0))

    selected = None
    seen = set()
    with gzip.GzipFile(fileobj=io.BytesIO(data['matches.jsonl.gz'])) as stream:
        for line in stream:
            row = json.loads(line)
            if row['id'] in seen:
                raise ValueError(f"场次重复 {row['id']}")
            seen.add(row['id'])
            if row['id'] == match_id:
                selected = row
            # The winner and the three arrays refer to seats, not global entrant IDs.
            for seat, index in enumerate(row['seats']):
                result = table[index]
                result['games'] += 1
                result['wins'] += seat == row['winner']
                result['score'] += row['scores'][seat]
                result['faults'] += row['faults'][seat]

    if len(seen) != MATCHES or (match_id is not None and selected is None):
        raise ValueError('赛程不完整。')
    for result in table:
        games = result['games']
        result['avg_score'] = round(result['score'] / games, 4)
        result['score'] = round(result['score'], 4)
        result['win_rate'] = round(result['wins'] / games, 4)
    table.sort(key=lambda t: (-t['avg_score'], -t['wins'], t['name']))
    for rank, result in enumerate(table, 1):
        result['rank'] = rank
    calculated = dict(scorer='fair-share@1.0', matches_completed=len(seen), table=table,
                      total_faults=sum(t['faults'] for t in table))
    if calculated != json.loads(data['standings.json']):
        raise ValueError('复算结果与正式榜不符。')
    return table, players, selected


def rerun(row, players):
    """Stage only checked inputs. Temporary files do not provide a sandbox."""
    from arena import chain_match, native_match

    lineup = [players[index] for index in row['seats']]
    names = [player['name'] for player in lineup]
    with tempfile.TemporaryDirectory(prefix='chain-h2-') as tmp:
        root = Path(tmp).resolve()
        for name, digest in GAME_HASHES.items():
            path = root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(checked(GAME / name, digest))
        field = chain_match.schedule(root, row['map'])[0]
        rules = json.loads((root / 'rules.json').read_bytes())

        def build(folder, entry):
            return str(native_match.build_program(folder, root / 'build', include=root / 'native/include',
                                                  entry=entry))

        referee = build(root / 'native', 'referee.cpp')
        commands = []
        for player in lineup:
            folder = root / player['id']
            folder.mkdir()
            (folder / 'bot.cpp').write_bytes(source(player))
            commands.append([build(folder, 'bot.cpp')])
        previous = Path.cwd()
        try:
            os.chdir(root)
            doc = asyncio.run(chain_match.run_match((referee, commands), names, rules, field, row['seed']))
        finally:
            os.chdir(previous)

    result = doc['RSLT']
    actual = dict(winner=result['winner'], scores=[result['scores'][str(k)] for k in range(4)],
                  ranks=result['ranks'], faults=[sum(f['seat'] == k for f in result['faults']) for k in range(4)])
    print(f"\n{row['id']}  地图 {row['map']}  种子 {row['seed']}")
    print('席位顺序  ' + '  '.join(f'{i} {name}' for i, name in enumerate(names)))
    for label, record in [('正式', row), ('重跑', actual)]:
        winner = names[record['winner']] if record['winner'] is not None else '平局'
        print(f"{label}  胜者 {winner}  得分 {record['scores']}  名次顺序 {record['ranks']}  异常 {record['faults']}")
    fields = {'winner': '胜者', 'scores': '得分', 'ranks': '名次顺序', 'faults': '异常次数'}
    changes = [label for key, label in fields.items() if row[key] != actual[key]]
    print('单局差异为' + '、'.join(changes) + '，正式榜不变。' if changes else '本次单局结果一致。')


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--match', metavar='m00001', help='复算后按原席位重跑一局，需要 C++17 编译器，无沙箱')
    args = parser.parse_args(argv)
    try:
        table, players, row = verify(args.match)
        print('名次    场次    胜场     胜率         总分    场均   异常  选手')
        for t in table:
            print(f"{t['rank']:>4} {t['games']:>7} {t['wins']:>7} {t['wins']/t['games']:>8.2%} "
                  f"{t['score']:>12.4f} {t['avg_score']:>7.4f} {t['faults']:>6}  {t['name']}")
        print('校验通过，58,240 场、16 人的复算结果与正式榜一致。')
        if row:
            print('正在临时目录编译并运行公开交卷。公开裁判的超时判定和编译环境可能影响结果。', flush=True)
            rerun(row, players)
    except (OSError, ValueError, RuntimeError) as exc:
        parser.exit(1, f'{exc}\n')


if __name__ == '__main__':
    if not sys.stdout.isatty():
        sys.stdout.reconfigure(encoding='utf-8')
        sys.stderr.reconfigure(encoding='utf-8')
    main()
