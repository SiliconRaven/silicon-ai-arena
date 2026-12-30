"""查询编程 Agent 版本，或按一个准确轮次导出配方、构建镜像。默认只读。"""
from __future__ import annotations

import argparse
from dataclasses import dataclass
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import stat
import subprocess
import tempfile

from arena import ROOT

DATA = ROOT / 'coding'
GAMES = ('chain', 'escort', 'element', 'element-teams', 'siege', 'dungeon', 'smash', 'mech', 'knockback')
RUNTIME_NOTE = '镜像不会自动禁用外网搜索或子代理，也不会自动应用赛时的上下文设置。'
VERSION = r'[0-9]+(?:\.[0-9]+)+(?:[-+][A-Za-z0-9.-]+)?'
AGY_HELPER = 'ce9a5067830a08740db7b159a656778be60ae7f21925abfaa8bc932a22504fbf'
# Keep the selected Docker context. No model credentials or implicit --build-arg NAME from the caller.
CLI_ENV = {'PATH', 'PATHEXT', 'SYSTEMROOT', 'WINDIR', 'COMSPEC', 'TEMP', 'TMP', 'TMPDIR', 'HOME',
           'USERPROFILE', 'APPDATA', 'LOCALAPPDATA', 'XDG_CONFIG_HOME', 'XDG_RUNTIME_DIR', 'SSH_AUTH_SOCK',
           'DOCKER_CONFIG', 'DOCKER_CONTEXT', 'DOCKER_HOST', 'DOCKER_TLS', 'DOCKER_TLS_VERIFY', 'DOCKER_CERT_PATH',
           'DOCKER_BUILDKIT', 'DOCKER_DEFAULT_PLATFORM', 'BUILDX_BUILDER', 'BUILDX_CONFIG'}


def _sha(data):
    return hashlib.sha256(data).hexdigest()


def _read(relative):
    """Callers supply only fixed paths or names with a restricted grammar. Reject linked parents as well."""
    path = DATA
    for part in ('', *relative.split('/')):
        path = path / part
        info = path.lstat()
        if stat.S_ISLNK(info.st_mode) or getattr(info, 'st_file_attributes', 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT:
            raise ValueError('归档路径包含链接')
    if not stat.S_ISREG(info.st_mode) or info.st_nlink != 1:
        raise ValueError('归档文件不是独立的普通文件')
    return path.read_bytes()


def _arguments(harness, version, args, dockerfile):
    """Only allow pinned version and distribution arguments used by these archived Dockerfiles."""
    ver = re.escape(version)
    if harness == 'agy':
        expected = {
            'AGY_URL': (r'https://storage\.googleapis\.com/antigravity-public/antigravity-cli/' + ver +
                        r'-[0-9]+/linux-x64/cli_linux_x64\.tar\.gz'),
            'AGY_SHA512': r'[0-9a-f]{128}',
        }
    elif harness == 'zcode':
        expected = {
            'ZCODE_CLI_VERSION': ver,
            'ZCODE_DEB_URL': (r'https://cdn-zcode\.z\.ai/zcode/electron/releases/([0-9.]+)/linux-x64/'
                              r'ZCode-\1-linux-x64\.deb'),
            'ZCODE_DEB_SHA512': r'[A-Za-z0-9+/]{86}==',
            'ZCODE_BUNDLE_SHA': r'[0-9a-f]{64}', 'ZCODE_BUILTIN_SHA': r'[0-9a-f]{64}',
        }
    elif harness == 'grok':
        expected = {
            'GROK_VERSION': ver,
            'GROK_TARBALL_URL': (r'https://registry\.npmjs\.org/@xai-official/grok-linux-x64/-/'
                                 r'grok-linux-x64-' + ver + r'\.tgz'),
            'GROK_TARBALL_SHA512': r'sha512-[A-Za-z0-9+/]{86}==',
            'GROK_BINARY_SHA256': r'[0-9a-f]{64}',
        }
    elif harness in ('codex', 'claude-code', 'kimi-code', 'opencode', 'dsh', 'qoder', 'codebuddy', 'pi'):
        expected = {harness.upper().replace('-', '_') + '_VERSION': ver}
    else:
        raise ValueError('未收录该 Agent 的构建参数')
    declared = set(re.findall(r'(?im)^[ \t]*ARG[ \t]+(\w+)', dockerfile.decode('utf-8-sig')))
    if not isinstance(args, dict) or args.keys() != expected.keys() or declared != expected.keys():
        raise ValueError('缺少构建参数或与原始配方不符')
    for key, pattern in expected.items():
        if not isinstance(args[key], str) or not re.fullmatch(pattern, args[key]):
            raise ValueError(f'构建参数 {key} 与归档版本或格式不符')


@dataclass
class Recipe:
    harness: str
    version: str
    args: dict
    files: dict

    def tag(self, game, rid):
        inputs = {name: _sha(raw) for name, raw in self.files.items()}
        digest = _sha(json.dumps([inputs, self.args], sort_keys=True).encode())
        return f'ai-arena-coding:{game}-{rid.lower()[:96]}-{digest[:12]}'

    def write(self, directory):
        directory.mkdir()
        for name, data in self.files.items():
            with (directory / name).open('xb') as f:
                f.write(data)


def recipe(row):
    harness, version = row.get('harness'), row.get('version')
    if not isinstance(version, str) or not re.fullmatch(VERSION, version):
        raise ValueError('缺少明确的 CLI 版本')
    if not isinstance(harness, str) or not re.fullmatch(r'[a-z][a-z0-9-]*', harness):
        raise ValueError('缺少有效的 Agent 名称')
    rid = row.get('round_id')
    if not isinstance(rid, str) or not re.fullmatch(r'[a-zA-Z0-9][a-zA-Z0-9._-]*', rid):
        raise ValueError('缺少有效的轮次编号')
    name = row.get('recipe')
    if not isinstance(name, str) or not re.fullmatch(r'recipes/(?:modern|legacy)/[0-9a-f]{64}\.Dockerfile', name):
        raise ValueError('缺少可核对的原始 Dockerfile')
    raw = _read(name)
    digest = _sha(raw)
    if Path(name).stem != digest or row.get('recipe_sha256', digest) != digest:
        raise ValueError('Dockerfile 摘要不符')
    _arguments(harness, version, row.get('build_args'), raw)
    files = {'Dockerfile': raw}
    context = row.get('build_context', {})
    if harness == 'agy':
        helper = f'recipes/modern/{AGY_HELPER}.py'
        if context != {'download_agy.py': helper}:
            raise ValueError('缺少指定的 download_agy.py 或存在额外文件')
        data = _read(helper)
        if _sha(data) != AGY_HELPER:
            raise ValueError('download_agy.py 摘要不符')
        files['download_agy.py'] = data
    elif context not in (None, {}):
        raise ValueError('配方包含未许可的上下文文件')
    return Recipe(harness, version, row['build_args'], files)


def _select(game, player, rid):
    rows = json.loads(_read(f'records/{game}.json'))
    if not isinstance(rows, list) or not all(isinstance(r, dict) and
                                             isinstance(r.get('round_id'), (str, type(None))) for r in rows):
        raise ValueError('赛段记录格式有误')
    selected = [r for r in rows if (rid is None or rid == r.get('round_id')) and
                (player is None or any(player.casefold() in str(r.get(k) or '').casefold()
                                       for k in ('player', 'player_name')))]
    if not selected:
        raise ValueError('没有匹配的记录，请核对选手名称和完整轮次编号')
    # A player filter must not hide a second, conflicting record for the same round.
    group = {}
    keys = {r.get('round_id') for r in selected}
    for r in rows:
        key = r.get('round_id')
        if key not in keys:
            continue
        try:
            item = recipe(r)
        except (ValueError, OSError) as exc:
            item = '配方文件不存在或无法读取' if isinstance(exc, OSError) else str(exc)
        if group.setdefault(key, item) != item:
            group[key] = '同一轮次的配方、版本或构建参数有冲突'
    print('赛段 | 选手 | 轮次 | Agent | CLI 版本 | 请求模型 | 强度 | 开始时间 UTC | 构建状态 | 说明')
    labels = []
    for r in selected:
        who = r.get('player_name') or r.get('player')
        if r.get('player') and who != r['player']:
            who = f"{who} ({r['player']})"
        details = (r.get('stage'), who, r.get('model'), r.get('effort'), r.get('started_utc'))
        labels.append('    ' + ' | '.join(' '.join(str(x or '—').split()) for x in details))
        values = [r.get('stage'), who, *(r.get(k) for k in ('round_id', 'harness', 'version', 'model',
                                                            'effort', 'started_utc'))]
        item = group[r.get('round_id')]
        values.extend(['配方齐全' if isinstance(item, Recipe) else f'不可构建（{item}）', r.get('note')])
        print(' | '.join(str(v) if v is not None and v != '' else '—' for v in values))
    return group.get(rid), labels


def _run(args):
    chosen, labels = _select(args.game, args.player, args.round)
    limits = 'MODERN_LIMITS.md' if args.game in ('chain', 'escort', 'element', 'element-teams', 'siege') else 'LEGACY_LIMITS.md'
    print(f'历史运行条件见 coding/{limits}。{RUNTIME_NOTE}', flush=True)
    if not (args.prepare or args.build):
        return
    if not isinstance(chosen, Recipe):
        raise ValueError(chosen)
    tag = chosen.tag(args.game, args.round)
    command = ['docker', 'build', '--tag', tag]
    for key, value in sorted(chosen.args.items()):
        command.extend(['--build-arg', f'{key}={value}'])
    if args.prepare:
        target = args.prepare
        if os.path.lexists(target):
            raise ValueError(f'目标已存在，请指定新目录 {target}')
        table = _read(limits).decode('utf-8-sig')
        if not table.strip():
            raise ValueError(f'历史运行条件表 coding/{limits} 为空')
        target.mkdir(parents=True)
        chosen.write(target / 'context')
        with (target / 'build-args.json').open('x', encoding='utf-8', newline='\n') as f:
            json.dump(chosen.args, f, ensure_ascii=False, indent=2, sort_keys=True)
            f.write('\n')
        with (target / 'RUNTIME.md').open('x', encoding='utf-8', newline='\n') as f:
            f.write(f'# 编程轮次 `{args.round}` 的运行条件\n\n'
                    f'游戏 `{args.game}`，编程工具 `{chosen.harness}`，CLI 版本 `{chosen.version}`。\n\n'
                    f'{RUNTIME_NOTE}\n\n'
                    '在下方条件表中查找工具名，再按游戏、赛段和选手名或编号核对例外。\n\n'
                    '    赛段 | 选手 | 请求模型 | 推理强度 | 开题时间 UTC\n')
            f.write('\n'.join(labels))
            f.write(f'\n\n以下为 `coding/{limits}` 全文。\n\n---\n\n{table}')
        print(f'已离线导出到 {target.absolute()}。请查看 RUNTIME.md。如需构建，请在该目录执行')
        print(shlex.join([*command, './context']))
    else:
        with tempfile.TemporaryDirectory(prefix='arena-coding-') as tmp:
            context = Path(tmp) / 'context'
            chosen.write(context)
            env = {k: v for k, v in os.environ.items() if k.upper() in CLI_ENV}
            subprocess.run([*command, '.'], cwd=context, env=env, stdin=subprocess.DEVNULL, check=True)
    print(f'镜像名 {tag}')
    print(f'构建成功后可进入容器  docker run --rm -it --entrypoint /bin/bash {tag}')


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument('game', choices=GAMES)
    parser.add_argument('--player', help='按公开选手名或编号筛选，忽略大小写')
    parser.add_argument('--round', help='精确匹配完整的编程轮次编号')
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--prepare', type=Path, help='只导出到新目录，不调用 Docker')
    mode.add_argument('--build', action='store_true', help='使用当前 Docker 上下文构建指定轮次的镜像')
    args = parser.parse_args(argv)
    if (args.build or args.prepare) and not args.round:
        parser.error('导出或构建时必须用 --round 指定完整轮次编号')
    try:
        _run(args)
    except subprocess.CalledProcessError as exc:
        parser.exit(1, f'Docker 构建失败，退出码 {exc.returncode}。\n')
    except (OSError, ValueError) as exc:
        parser.exit(1, f'{exc}\n')


if __name__ == '__main__':
    main()
