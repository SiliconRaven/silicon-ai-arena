"""Shared match audit contract. Only the local registry selects executable code."""
import argparse
import asyncio
import hashlib
from importlib import import_module
import json
from pathlib import Path
import re
import subprocess
import sys

SCHEMA = 'aae.audit/1'
LEGACY_CHAIN = 'aae.chain.audit/2'
# Game ID -> wire format and trusted adapter. A replay cannot specify a command or module.
ADAPTERS = {
    'chain': ('aae-step-1', 'audit_step'),
    'element': ('aae-step-1', 'audit_step'),
    'element-teams': ('aae-step-1', 'audit_step'),
    'knockback': ('kb-native-records-1', 'audit_native'),
    'smash': ('sm-native-records-1', 'audit_native'),
    'mech': ('me-native-records-1', 'audit_native'),
    'dungeon': ('dungeon-orders/1', 'audit_dungeon'),
    'escort': ('Q1/A1', 'audit_escort'),
}


def sha(data):
    return hashlib.sha256(data).hexdigest()


def digest(value):
    return sha(json.dumps(value, sort_keys=True, separators=(',', ':'), allow_nan=False).encode())


def begin(game, seed, fingerprint, meta, **extra):
    return dict(schema=SCHEMA, game=game, protocol=ADAPTERS[game][0], seed=seed,
                refereeSha256=fingerprint, metaSha256=digest(meta), steps=[], **extra)


def record(trace, observations, inputs, **extra):
    """One entry per decision, in seat order. Null hashes mean no packet was attempted."""
    trace['steps'].append(dict(obsSha256=observations, inputs=inputs,
                               inputsSha256=[digest(value) for value in inputs], **extra))


def check(recorded, actual, path):
    """Compare JSON values strictly, reporting a location without dumping player data."""
    if type(recorded) is type(actual):
        if isinstance(actual, dict) and recorded.keys() == actual.keys():
            for key, value in actual.items():
                check(recorded[key], value, f'{path}.{key}')
            return
        if isinstance(actual, list) and len(recorded) == len(actual):
            for i, value in enumerate(actual):
                check(recorded[i], value, f'{path}[{i}]')
            return
        if not isinstance(actual, (dict, list)) and recorded == actual:
            return
    raise ValueError(f'{path} 不一致')


def identity(trace, fingerprint, allow_different):
    if not re.fullmatch('[0-9a-f]{64}', trace['refereeSha256']):
        raise ValueError('AUDIT.refereeSha256 无效')
    if fingerprint != trace['refereeSha256']:
        if not allow_different:
            raise ValueError('裁判 SHA-256 不同，跨构建比对请指定 --allow-different-referee')
        print('警告：裁判 SHA-256 不同，仅核对行为', file=sys.stderr)


def game_id(trace):
    return 'chain' if trace.get('schema') == LEGACY_CHAIN else trace.get('game')


def frames(doc):
    return doc['FRAM'] if 'META' in doc else doc['frames']


def transition(doc, turn, frame, done):
    """Require one frame per decision and a terminal response exactly at the recorded end."""
    label = 'FRAM' if 'META' in doc else 'frames'
    check(frames(doc)[turn+1], frame, f'turn={turn} {label}[{turn+1}]')
    check(done, turn == len(doc['AUDIT']['steps'])-1, f'turn={turn} done')


def validate(doc):
    if not isinstance(doc, dict) or 'AUDIT' not in doc:
        raise ValueError('缺少 AUDIT，请用 --audit 生成回放')
    trace = doc['AUDIT']
    if not isinstance(trace, dict) or trace.get('schema') not in (SCHEMA, LEGACY_CHAIN):
        raise ValueError('AUDIT.schema 无效')
    name = game_id(trace)
    if not isinstance(name, str) or name not in ADAPTERS:
        raise ValueError('未知审计游戏')
    protocol, adapter = ADAPTERS[name]
    if ('META' in doc) != (protocol == 'aae-step-1'):
        raise ValueError('回放格式与协议不一致')
    if trace['schema'] == LEGACY_CHAIN:
        if 'game' in trace or 'protocol' in trace:
            raise ValueError('AUDIT.schema 不一致')
        seed = doc['META']['seed']
    else:
        check(trace['protocol'], protocol, 'AUDIT.protocol')
        seed = trace['seed']
    if type(seed) is not int or not 0 <= seed < 2**31:
        raise ValueError('AUDIT.seed 无效')
    steps = trace['steps']
    if not isinstance(steps, list) or not steps:
        raise ValueError('AUDIT.steps 长度无效')
    timeline = frames(doc)
    if not isinstance(timeline, list):
        raise ValueError('帧格式无效')
    check(len(timeline), len(steps) + 1, 'FRAM 长度')
    return name, adapter, seed


def inputs_at(step, turn, count):
    if not isinstance(step, dict) or not {'inputs', 'inputsSha256', 'obsSha256'} <= step.keys():
        raise ValueError(f'turn={turn} AUDIT.steps 格式无效')
    if not isinstance(step['obsSha256'], list) or len(step['obsSha256']) != count:
        raise ValueError(f'turn={turn} obsSha256 席位数无效')
    inputs = step['inputs']
    if not isinstance(inputs, list) or len(inputs) != count:
        raise ValueError(f'turn={turn} inputs 席位数无效')
    check(step['inputsSha256'], [digest(a) for a in inputs], f'turn={turn} inputsSha256')
    return inputs


async def verify(doc, *, allow_different_referee=False):
    from arena.public_match import GAMES
    name, adapter, seed = validate(doc)
    if name not in GAMES:
        raise ValueError('当前安装包缺少此游戏')
    module = import_module('arena.' + adapter)
    settlement = await module.verify(GAMES[name], doc, seed, allow_different_referee)
    if doc['AUDIT']['schema'] != LEGACY_CHAIN:
        check(doc['AUDIT']['settlement'], settlement, 'AUDIT.settlement')
    return len(doc['AUDIT']['steps'])


def compare_verified(first, second):
    """Compare two verified simulations. Ignore transport timings and presentation."""
    left, right = first['AUDIT'], second['AUDIT']
    check(game_id(left), game_id(right), 'AUDIT.game')
    if 'META' in first:
        check(first['META'], second['META'], 'META')
    else:
        check(left['seed'], right['seed'], 'AUDIT.seed')
        check(left['metaSha256'], right['metaSha256'], 'AUDIT.metaSha256')
    fa, fb = frames(first), frames(second)
    check(fa[0], fb[0], 'FRAM[0]')

    def faults(doc, turn):
        return [f for f in doc.get('RSLT', {}).get('faults', []) if f['turn'] == turn]

    check(faults(first, -1), faults(second, -1), 'init faults')
    a, b = left['steps'], right['steps']
    for turn, (x, y) in enumerate(zip(a, b)):
        where = f'turn={turn}'
        check(faults(first, turn), faults(second, turn), f'{where} faults')
        for key in ('obsSha256', 'inputs', 'inputsSha256', 'faults', 'stateSha256'):
            check(x.get(key), y.get(key), f'{where} {key}')
        if 'ACTN' in first:
            check(first['ACTN'][turn], second['ACTN'][turn], f'{where} ACTN')
        check(fa[turn+1], fb[turn+1], f'{where} FRAM[{turn+1}]')
        check(turn == len(a)-1, turn == len(b)-1, f'{where} done')
    if 'RSLT' in first:
        from arena.audit_step import engine_events
        check(engine_events(first), engine_events(second), 'EVNT')
        check(first['RSLT'], second['RSLT'], 'RSLT')
    else:
        check(first.get('result', left.get('result')), second.get('result', right.get('result')), 'result')
    if 'settlement' in left and 'settlement' in right:
        check(left['settlement'], right['settlement'], 'AUDIT.settlement')


def unique_keys(pairs):
    obj = dict(pairs)
    if len(obj) != len(pairs):
        raise ValueError('回放 JSON 含重复字段')
    return obj


def load(path):
    def invalid_number(_):
        raise ValueError('回放 JSON 含非有限数字')

    return json.loads(path.read_bytes(), object_pairs_hook=unique_keys, parse_constant=invalid_number)


def main():
    parser = argparse.ArgumentParser(description='仅运行本地裁判，逐回合核验 --audit 回放')
    parser.add_argument('replay', type=Path)
    parser.add_argument('--compare', type=Path, help='再核验另一局，定位两份记录的首个差异')
    parser.add_argument('--allow-different-referee', action='store_true', help='允许裁判摘要不同，仍严格核对行为')
    args = parser.parse_args()
    stage = '核验'
    try:
        doc = load(args.replay)
        turns = asyncio.run(verify(doc, allow_different_referee=args.allow_different_referee))
        if args.compare:
            stage = '第二份回放核验'
            other = load(args.compare)
            asyncio.run(verify(other, allow_different_referee=args.allow_different_referee))
            stage = '两局比对'
            compare_verified(doc, other)
    except (asyncio.TimeoutError, ValueError, KeyError, TypeError, IndexError, AttributeError, OSError,
            RuntimeError, OverflowError, subprocess.SubprocessError) as exc:
        parser.exit(1, f'{stage}失败：{exc}\n')
    result = '两局记录一致' if args.compare else '回放核验通过'
    print(f'{result}，共 {turns} 回合（未重跑选手，不复测进程时限）')


if __name__ == '__main__':
    main()
