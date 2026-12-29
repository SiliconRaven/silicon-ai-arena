"""Re-simulate a local Chain audit replay with the native referee alone."""
import argparse
import asyncio
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys

from arena import chain_match as chain
from arena.public_match import CHAIN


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


def fault_turns(faults, count, turns):
    """-1 means failed during init. A healthy seat never reaches its sentinel."""
    if not isinstance(faults, list):
        raise ValueError('RSLT.faults 格式无效')
    stops = [turns] * count
    for fault in faults:
        if not isinstance(fault, dict) or fault.keys() != {'seat', 'turn', 'reason'}:
            raise ValueError('RSLT.faults 格式无效')
        seat, turn, reason = fault['seat'], fault['turn'], fault['reason']
        if (type(seat) is not int or not 0 <= seat < count or stops[seat] != turns
                or type(turn) is not int or not -1 <= turn < turns or reason not in chain.FAULT_REASONS
                or (turn >= 0 and reason == '未就绪')
                or (turn == -1 and reason in ('动作格式或回合号有误', '动作参数有误'))):
            raise ValueError('RSLT.faults 席位、回合或原因无效')
        stops[seat] = turn
    return stops


def validate(doc):
    if 'AUDIT' not in doc:
        raise ValueError('缺少 AUDIT，请用 --audit 生成链球回放')
    trace, meta = doc['AUDIT'], doc['META']
    check(doc['schema'], 'aae.replay/1', 'schema')
    check(trace['schema'], chain.AUDIT_SCHEMA, 'AUDIT.schema')
    check(trace['metaSha256'], chain.digest(meta), 'META.sha256')
    if not re.fullmatch('[0-9a-f]{64}', trace['refereeSha256']):
        raise ValueError('AUDIT.refereeSha256 无效')
    seed = meta['seed']
    names = [s['label'] for s in meta['seats']]
    if (type(seed) is not int or not 0 <= seed < 2**31 or not 2 <= len(names) <= 4
            or not all(isinstance(n, str) for n in names)):
        raise ValueError('META 种子或席位无效')
    # Rebuild from local rules (including the key order used on the wire).
    if meta['map'] == 'all':
        raise ValueError('META.map 需要具体地图')
    field, = chain.schedule(CHAIN.root, meta['map'])
    local = chain.match_meta(names, CHAIN.rules, field, seed)
    check(meta, local, 'META')
    steps = trace['steps']
    if not isinstance(steps, list) or not 1 <= len(steps) <= local['rules']['match']['max_ticks']:
        raise ValueError('AUDIT.steps 长度无效')
    check(len(doc['ACTN']), len(steps), 'ACTN 长度')
    check(len(doc['FRAM']), len(steps) + 1, 'FRAM 长度')
    check(doc['RSLT']['turns'], len(steps), 'RSLT.turns')
    faults = doc['RSLT']['faults']
    stops = fault_turns(faults, len(names), len(steps))
    check(trace['faultsSha256'], chain.digest(faults), 'RSLT.faultsSha256')
    return local, steps, stops


def packet_hash(packet):
    return hashlib.sha256(chain.encode(packet)).hexdigest()


def check_step(step, turn, obs, stops):
    where = f'turn={turn}'
    if not isinstance(step, dict) or step.keys() != {'inputs', 'inputsSha256', 'obsSha256'}:
        raise ValueError(f'{where} AUDIT.steps 格式无效')
    # The failing turn still attempts a request. Subsequent turns skip that seat.
    hashes = [packet_hash(chain.observation(turn, obs[str(i)])) if turn <= stop else None
              for i, stop in enumerate(stops)]
    check(step['obsSha256'], hashes, f'{where} obsSha256')
    inputs = step['inputs']
    if not isinstance(inputs, list) or len(inputs) != len(stops):
        raise ValueError(f'{where} inputs 席位数无效')
    for seat, action in enumerate(inputs):
        path = f'{where} inputs[{seat}]'
        if turn >= stops[seat]:
            check(action, {}, path)
        else:
            try:
                expected = chain.Seat.action(action)
            except (AttributeError, ValueError) as exc:
                raise ValueError(f'{path} 动作无效') from exc
            check(action, expected, path)
    check(step['inputsSha256'], [chain.digest(a) for a in inputs], f'{where} inputsSha256')
    return inputs


async def verify(doc, *, allow_different_referee=False):
    meta, steps, stops = validate(doc)
    check(doc['AUDIT']['initSha256'], [packet_hash(chain.player_init(meta, i)) for i in range(len(stops))],
          'initSha256')
    exe, _ = chain.prepare(CHAIN.root, [])
    binary = hashlib.sha256(Path(exe).read_bytes()).hexdigest()
    if binary != doc['AUDIT']['refereeSha256']:
        if not allow_different_referee:
            raise ValueError('裁判二进制 SHA-256 不同，跨构建比对请指定 --allow-different-referee')
        print('警告：裁判二进制 SHA-256 不同，仅核对行为', file=sys.stderr)
    async with chain.process([exe], limit=2**20) as referee:
        state = await chain.round_trip(referee, dict(t='init', rules=meta['rules'], seed=meta['seed'],
                                                     seats=meta['seats']))
        check(state['done'], False, 'init done')
        check(doc['FRAM'][0], state['frame'], 'FRAM[0]')
        events = doc['EVNT']
        offset = len(state['events'])
        check(events[:offset], state['events'], 'init EVNT')
        for turn, step in enumerate(steps):
            where = f'turn={turn}'
            inputs = check_step(step, turn, state['obsBySeat'], stops)
            state = await chain.round_trip(referee, dict(t='step', actions=dict(enumerate(inputs))))
            seats = {k: {'effectiveAction': v} for k, v in state['effectiveActions'].items()}
            check(doc['ACTN'][turn], dict(turn=turn, seats=seats), f'{where} ACTN')
            check(doc['FRAM'][turn+1], state['frame'], f'{where} FRAM[{turn+1}]')
            end = offset + len(state['events'])
            check(events[offset:end], state['events'], f'{where} EVNT')
            offset = end
            check(state['done'], turn == len(steps)-1, f'{where} done')
        check(len(events), offset, 'EVNT 长度')
        check(doc['RSLT'], dict(state['result'], turns=len(steps), faults=doc['RSLT']['faults']), 'RSLT')
    return len(steps)


def compare_verified(first, second):
    """Identify the first divergence between two individually verified runs."""
    check(first['META'], second['META'], 'META')
    check(first['FRAM'][0], second['FRAM'][0], 'FRAM[0]')

    def faults(doc, turn):
        return [f for f in doc['RSLT']['faults'] if f['turn'] == turn]

    check(faults(first, -1), faults(second, -1), 'init faults')
    a, b = first['AUDIT']['steps'], second['AUDIT']['steps']
    for turn, (left, right) in enumerate(zip(a, b)):
        where = f'turn={turn}'
        check(left['obsSha256'], right['obsSha256'], f'{where} obsSha256')
        check(faults(first, turn), faults(second, turn), f'{where} faults')
        check(left['inputs'], right['inputs'], f'{where} inputs')
        check(left['inputsSha256'], right['inputsSha256'], f'{where} inputsSha256')
        check(first['ACTN'][turn], second['ACTN'][turn], f'{where} ACTN')
        check(first['FRAM'][turn+1], second['FRAM'][turn+1], f'{where} FRAM[{turn+1}]')
        check(turn == len(a)-1, turn == len(b)-1, f'{where} done')
    check(first['EVNT'], second['EVNT'], 'EVNT')
    check(first['RSLT'], second['RSLT'], 'RSLT')


def unique_keys(pairs):
    obj = dict(pairs)
    if len(obj) != len(pairs):
        raise ValueError('回放 JSON 含重复字段')
    return obj


def main():
    parser = argparse.ArgumentParser(description='只启动本地链球裁判，逐回合核验 --audit 回放')
    parser.add_argument('replay', type=Path)
    parser.add_argument('--compare', type=Path, help='再核验另一局，定位两份记录的首个差异')
    parser.add_argument('--allow-different-referee', action='store_true', help='允许裁判二进制摘要不同，仍严格核对行为')
    args = parser.parse_args()
    stage = '核验'
    try:
        doc = json.loads(args.replay.read_bytes(), object_pairs_hook=unique_keys)
        turns = asyncio.run(verify(doc, allow_different_referee=args.allow_different_referee))
        if args.compare:
            stage = '第二份回放核验'
            other = json.loads(args.compare.read_bytes(), object_pairs_hook=unique_keys)
            asyncio.run(verify(other, allow_different_referee=args.allow_different_referee))
            stage = '两局比对'
            compare_verified(doc, other)
    except (ValueError, KeyError, TypeError, IndexError, AttributeError, OSError, RuntimeError,
            subprocess.SubprocessError) as exc:
        parser.exit(1, f'{stage}失败：{exc}\n')
    result = '两局记录一致' if args.compare else '链球核验通过'
    print(f'{result}，共 {turns} 回合（未重跑选手，故障仅核对记录与默认动作）')


if __name__ == '__main__':
    main()
