"""解压原版测评工作区，或在本机直接与陪练打一局。只运行可信代码。"""
from __future__ import annotations

import argparse
import os
from pathlib import Path, PurePosixPath
import shutil
import stat
import subprocess
import sys
import zipfile

from arena import ROOT, element_teams, escort_match, native_match, public_match


PLAYERS = {
    'chain': ['brawler', 'anchor', 'whipmaster'],
    'knockback': ['striker', 'warden', 'roamer'],
    'smash': ['striker', 'warden', 'roamer'],
    'dungeon': ['baseline'],
    'mech': ['baseline', 'rush', 'orbit'],
    'element': ['pyro', 'storm', 'sage'],
    'siege': ['starter'],
}

# (目录给 AI 打开, 交卷目录填给 --bot 或网页控制台)
WORKSPACE_LAYOUT = {
    'chain': ('workspace', 'workspace/submission'),
    'knockback': ('workspace', 'workspace/submission'),
    'smash': ('workspace', 'workspace/submission'),
    'dungeon': ('workspace', 'workspace/submission'),
    'escort': ('workspace', 'workspace'),
    'mech': ('workspace/round-1', 'workspace/round-1/starter/submission'),
    'element': ('workspace', 'workspace'),
    'element-teams': ('workspace', 'workspace'),
    'siege': ('workspace', 'workspace/submission'),
}


def safe_extract(archive_path: Path, target: Path):
    """Extract a reviewed workspace.zip into a new directory without symlink or path traversal risks."""
    if os.path.lexists(target):
        raise ValueError(f'目录或文件已存在，请换个新路径：{target}')
    if archive_path.resolve() != archive_path or not archive_path.is_file():
        raise ValueError(f'找不到有效的测评工作区压缩包：{archive_path}')
    entries = []
    with zipfile.ZipFile(archive_path) as archive:
        for info in archive.infolist():
            mode = info.external_attr >> 16
            if stat.S_ISLNK(mode):
                raise ValueError(f'工作区压缩包包含不受支持的符号链接：{info.filename}')
            if '\\' in info.filename or ':' in info.filename:
                raise ValueError(f'工作区压缩包包含非法路径：{info.filename}')
            rel = PurePosixPath(info.filename)
            if rel.is_absolute() or '..' in rel.parts:
                raise ValueError(f'工作区压缩包包含越界路径：{info.filename}')
            entries.append((info, rel))
        target.mkdir(parents=True)
        resolved_target = target.resolve()
        try:
            for info, rel in entries:
                if not rel.parts:
                    continue
                dest = (resolved_target / Path(*rel.parts)).resolve()
                if not dest.is_relative_to(resolved_target):
                    raise ValueError(f'工作区压缩包包含越界路径：{info.filename}')
                if info.is_dir():
                    dest.mkdir(parents=True, exist_ok=True)
                else:
                    dest.parent.mkdir(parents=True, exist_ok=True)
                    with archive.open(info) as src, dest.open('wb') as dst:
                        shutil.copyfileobj(src, dst)
        except Exception:
            shutil.rmtree(target, ignore_errors=True)
            raise


def prepare(game, target: Path):
    archive_path = game.root / 'workspace.zip'
    safe_extract(archive_path, target)
    agent_rel, submit_rel = WORKSPACE_LAYOUT[game.id]
    agent_dir = (target / agent_rel).absolute()
    submit_dir = target / submit_rel
    print(f'已解压 {game.title} 原版测评工作区到 {target.absolute()}')
    print(f'只把下面这个目录交给编程 AI（勿给含其他选手源码的整个仓库）：')
    print(f'  {agent_dir}')
    print('只在本地写程序试打时，让 AI 跳过线上赛务、计时和 Docker 步骤即可。')
    print(f'写完后在仓库根目录试打陪练，或在网页控制台填入同一目录挑战视频选手：')
    print(f'  python -m arena.play {game.id} --bot "{submit_dir}"')


def _hint_submission(folder: Path, entry_file: str) -> str:
    for rel in ('submission', 'workspace/submission', 'workspace',
                'round-1/starter/submission', 'round-2/starter/submission',
                'workspace/round-1/starter/submission', 'workspace/round-2/starter/submission',
                'starter/submission'):
        candidate = folder / rel
        if (candidate / entry_file).is_file():
            return f'（检测到交卷目录可能是：{candidate}）'
    return ''


def play(game, bot):
    folder = bot if bot is not None else game.root / 'workspace/baseline'
    if not (folder / game.entry_file).is_file():
        hint = _hint_submission(folder, game.entry_file)
        raise ValueError(f'请指定包含 {game.entry_file} 的程序目录：{folder}{hint}')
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
        bots = (element_teams.lineup(game, ['self', 'pyro'], folder) if game.id == 'element-teams'
                else public_match.select(folder, PLAYERS[game.id], game=game))
        # A siege is two halves on one map, so that a hand-in both defends and attacks.
        result = public_match.play(bots, games=2 if game.id == 'siege' else 1, seed=1, game=game, on_match=matches.append)
    if game.id == 'siege':
        return _show_siege(result, matches)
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


def _show_siege(result, matches):
    for match in matches:
        for note in match['notes']:
            print(f'提示：{note}')
        print(f"{match['map_name']} · {match['defender']}守 {match['defense']:.3f} : {match['attack']:.3f} {match['attacker']}攻 · {match['outcome']}")
        for fault in match['faults']:
            print(f"  程序异常 {fault['name']} 第 {fault['turn']} 回合 {fault['reason']}")
    for row in result['totals']:
        print(f"{row['name']}  总分 {row['score']:.2f}  进攻 {row['attack']:.2f}  防守 {row['defense']:.2f}")
    print(f"结果目录 {ROOT / 'output' / result['output']}")
    print('在仓库根目录运行 python server.py，然后用浏览器打开')
    for match in matches:
        print('http://127.0.0.1:8786' + match['replay'])


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument('game', choices=public_match.GAMES)
    group = parser.add_mutually_exclusive_group()
    group.add_argument('--prepare', type=Path, help='将原版测评工作区 workspace.zip 解压到新目录')
    group.add_argument('--bot', type=Path, help='用这个交卷目录的程序打一局，默认使用内置示例')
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
