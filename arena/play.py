"""准备一份独立的起步程序，或在本机与陪练打一局。只运行可信代码。"""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

from arena import ROOT, escort_match, native_match, public_match


PLAYERS = {
    'chain': ['brawler', 'anchor', 'whipmaster'],
    'knockback': ['striker', 'warden', 'roamer'],
    'smash': ['striker', 'warden', 'roamer'],
    'dungeon': ['baseline'],
    'mech': ['baseline', 'rush', 'orbit'],
}


def local_rules(game, text):
    """Keep mechanics and interfaces, omitting event workflows and other workspace layouts."""
    def section(start, end):
        i = text.index(start)
        return text[i:text.index(end, i)].strip()

    if game.id == 'chain':
        body = '\n\n'.join([section('坐标约定', '## 2.'), '## 2. 对局节奏',
                            section('- 模拟频率', '- 每席一个独立'), section('## 3.', '### 11.3')])
        body = body.replace('在网页中勾选选手决定人数。', '').replace('native/include/', '')
        body = body.replace('game/maps.json', 'maps.json')
    elif game.id == 'dungeon':
        body = section('每局', '完整参数见') + '\n\n' + section('## 编成', '本地运行使用')
    elif game.id == 'knockback':
        body = '\n\n'.join([section('## 目标与程序文件', '## 程序'), section('## 时间', '本地多局汇总'),
                            section('## 观察', '## 回放')]).replace('（交卷不可用的算第 0 个 tick）', '')
    elif game.id == 'smash':
        body = section('长度单位', '## 本地程序') + '\n\n' + text[text.index('## 程序'):]
    elif game.id == 'mech':
        body = section('规则版本', '### 时间').replace('submission/', '').replace('baseline/bot.cpp', 'bot.cpp')
        body = body.replace('规则细节以 `native/include/engine.hpp` 为准。', '')
        body = body.replace(section('你的程序和队友', '\n\n'), '两台机甲各自决策，观察队友位置和动作来配合。')
    else:  # Escort's full rules also contain team meetings, upload instructions and a timer.
        body = '\n\n'.join([
            '## 1. 三队各四人。每席都运行你的程序，只有 Slot 0 可以操控无人机。',
            section('- **自动推车', '  - 除了这两样'), section('- **胜负与积分', '  - **并列'),
            '本地按推车进度排名，并列的队共用较高名次，按该名次直接计分。',
            section('## 2.', '## 4.'), '## 4. 决策接口', section('- 编辑 **`bot.cpp`', '  - **编码完全'),
            section('## 6.', '## 7.'), text[text.index('## 附录'):],
        ]).replace('game/rules.json', 'rules.json')
    return f'# {game.title} · 本地玩法\n\n{body.strip()}\n'


def starter_files(game) -> dict[str, bytes]:
    """The same allowlisted files go into a new local folder and a public play.zip."""
    def read(name):
        source = game.root / name
        if source.resolve() != source:
            raise ValueError(f'起步材料不能是链接：{name}')
        return source.read_text(encoding='utf-8')

    # Never walk user-editable directories or copy workspace/my-bot, entrants or practice.
    def baseline(name):
        return read('workspace/baseline/' + name)

    files = {'RULES.md': local_rules(game, read('workspace/RULES.md'))}
    params = json.loads(read('game/rules.json' if game.id in ('dungeon', 'escort') else 'rules.json'))
    for key in ('comment', 'sandbox', 'practice', 'console', 'invariants'):
        params.pop(key, None)
    files['rules.json'] = json.dumps(params, indent=2, ensure_ascii=False) + '\n'
    if game.id == 'dungeon':
        files.update({name: baseline(name) for name in ('bot.py', 'squad.json')})
        hint = '修改 `bot.py` 中的 `step`。想调整机器人编成，可以改 `squad.json`。只用 Python 标准库。'
    else:
        files['bot.cpp'] = baseline('bot.cpp')
        if game.id == 'chain':
            files['bot.cpp'] = ''.join(line for line in files['bot.cpp'].splitlines(keepends=True)
                                       if not line.startswith('// Build from the repository root'))
            for name in ('engine.hpp', 'json.hpp'):
                files[name] = read('native/include/' + name)
            files['maps.json'] = read('game/maps.json')
            hint = '修改 `bot.cpp` 中的 `decide`，保留读写消息的 `main`。'
        elif game.id == 'escort':
            for name in ('bots/starter.hpp', 'bots/nav.hpp', 'include/engine.hpp', 'include/json.hpp'):
                files['native/' + name] = read('native/' + name).replace('workspace/RULES.md', 'RULES.md')
            # The runner includes the same SDK before bot.cpp inside a seat namespace.
            # Prefer that SDK over the local reference copy to avoid duplicate types.
            files['bot.cpp'] = files['bot.cpp'].replace('"native/bots/starter.hpp"', '<native/bots/starter.hpp>')
            files['bot.cpp'] = files['bot.cpp'].replace('1 Team = 4 Independent Models:', 'One program for all 4 slots:')
            hint = '只改 `bot.cpp` 的 `decide_self`，保留头文件引用。四席共用这份程序，可按 slot 分工。'
        else:
            files['bot.cpp'] = files['bot.cpp'].replace(' This is baseline/bot.cpp in the contestant package.', '')
            for name in ('baseline_policy.hpp', 'step_worker.hpp', 'json.hpp'):
                files['include/' + name] = baseline('include/' + name)
            hint = '修改 `include/baseline_policy.hpp` 里的 `step` 函数，保留 `bot.cpp` 的程序入口。'
            if game.id == 'mech':
                files['loadout.json'] = baseline('loadout.json')
                hint += '可以调整 `loadout.json`。队友使用基准配装，占 51 金，你最多用 89 金。'
        hint = '使用 C++17。' + hint
    files['README.md'] = (
        f'# {game.title}\n\n请在这个文件夹里写一个你喜欢的游戏策略。先读 RULES.md，再看起步程序。\n\n'
        f'{hint}\n\n只用这里提供的材料，不访问外部服务。保留文件名和目录结构，直接保存修改。'
        '不要安装工具、启动计时器或运行比赛。写好后告诉我策略怎么工作，我会在本机试一局。\n'
    )
    license_path = ROOT / 'LICENSE'
    if license_path.resolve() != license_path:
        raise ValueError('起步材料不能是链接：LICENSE')
    return {'LICENSE': license_path.read_bytes(), **{name: data.encode('utf-8') for name, data in files.items()}}


def prepare(game, target: Path):
    if os.path.lexists(target):
        raise ValueError(f'目录或文件已存在，请换个新路径：{target}')
    files = starter_files(game)
    target.mkdir(parents=True)
    for name, data in files.items():
        path = target / name
        path.parent.mkdir(exist_ok=True, parents=True)
        with path.open('xb') as stream:
            stream.write(data)
    print(f'已准备好 {target.absolute()}。只把这个文件夹交给 AI，先读 README.md。')
    print(f'写好后回到原目录运行 python -m arena.play {game.id} --bot "{target}"')


def play(game, bot):
    folder = bot if bot is not None else game.root / 'workspace/baseline'
    if not (folder / game.entry_file).is_file():
        raise ValueError(f'请指定包含 {game.entry_file} 的程序目录：{folder}')
    if game.id != 'dungeon':
        try:
            compiler = native_match.compiler()
        except SystemExit:
            compiler = None
        if not compiler or not shutil.which(compiler):
            raise ValueError('需要支持 C++17 的 g++，请检查 PATH 或 CXX。')
    print(f'{game.title} · 在本机运行一局，请只使用可信程序。', flush=True)
    matches = []
    if game.id == 'escort':
        teams = [[kind] * 4 for kind in ('self', 'tier1_weak', 'tier2_mid')]
        lineup = escort_match.resolve_lineup(game, teams, bot_folder=folder)
        result = escort_match.play(lineup, games=1, seed=1, game=game, on_match=matches.append)
    else:
        bots = public_match.select(folder, PLAYERS[game.id], game=game)
        result = public_match.play(bots, games=1, seed=1, game=game, on_match=matches.append)
    for row in result['totals']:
        faults = f"  程序异常 {row['faults']}" if row.get('faults') else ''
        print(f"{row['name']}  得分 {row['score']}  击杀 {row['kills']}{faults}")
    output = ROOT / 'output' / result['output']
    print(f'结果目录 {output}')
    replay = matches[0]['replay']
    if replay.endswith('.html'):
        print(f'双击查看回放 {output / Path(replay).name}')
    else:
        print('在仓库根目录运行 python server.py，然后用浏览器打开')
        print('http://127.0.0.1:8786' + replay)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument('game', choices=public_match.GAMES)
    group = parser.add_mutually_exclusive_group()
    group.add_argument('--prepare', type=Path, help='只创建新的程序目录')
    group.add_argument('--bot', type=Path, help='用这个目录的程序打一局，默认使用内置示例')
    args = parser.parse_args(argv)
    game = public_match.GAMES[args.game]
    try:
        if args.prepare is not None:
            prepare(game, args.prepare.expanduser())
        else:
            play(game, args.bot.expanduser() if args.bot is not None else None)
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as exc:
        parser.exit(1, f'出错：{exc}\n')


if __name__ == '__main__':
    if not sys.stdout.isatty():
        sys.stdout.reconfigure(encoding='utf-8')
        sys.stderr.reconfigure(encoding='utf-8')
    main()
