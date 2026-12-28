"""Re-simulate a local Chain audit replay with the native referee alone."""
import argparse
import asyncio
import hashlib
import json
from pathlib import Path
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
        if recorded == actual and not isinstance(actual, (dict, list)):
            return
    raise ValueError(f'{path} 不一致')


def validate(doc):
    if 'AUDIT' not in doc:
        raise ValueError('缺少 AUDIT，请用 --audit 生成链球回放')
    trace, meta = doc['AUDIT'], doc['META']
    check(doc['schema'], 'aae.replay/1', 'schema')
    check(trace['schema'], 'aae.chain.audit/1', 'AUDIT.schema')
    check(trace['metaSha256'], chain.digest(meta), 'META.sha256')
    fingerprint = trace['refereeSha256']
    if not isinstance(fingerprint, str) or len(fingerprint) != 64 or any(c not in '0123456789abcdef' for c in fingerprint):
        raise ValueError('AUDIT.refereeSha256 无效')
    seed = meta['seed']
    names = [s['label'] for s in meta['seats']]
    if (type(seed) is not int or not 0 <= seed < 2**31 or not 2 <= len(names) <= 4
            or not all(isinstance(n, str) for n in names)):
        raise ValueError('META 种子或席位无效')
    # Only use the installed game's maps and rules in native code.
    if meta['map'] == 'all':
        raise ValueError('META.map 需要具体地图')
    field, = chain.schedule(CHAIN.root, meta['map'])
    check(meta, chain.match_meta(names, CHAIN.rules, field, seed), 'META')
    steps = trace['steps']
    if not isinstance(steps, list) or not 1 <= len(steps) <= meta['rules']['match']['max_ticks']:
        raise ValueError('AUDIT.steps 长度无效')
    check(len(doc['ACTN']), len(steps), 'ACTN 长度')
    check(len(doc['FRAM']), len(steps) + 1, 'FRAM 长度')
    check(doc['RSLT']['turns'], len(steps), 'RSLT.turns')
    return meta, steps


async def verify(doc):
    meta, steps = validate(doc)
    exe, _ = chain.prepare(CHAIN.root, [])
    binary = hashlib.sha256(Path(exe).read_bytes()).hexdigest()
    if binary != doc['AUDIT']['refereeSha256']:
        print('警告：裁判二进制 SHA-256 不同，继续核对行为', file=sys.stderr)
    async with chain.process([exe], limit=2**20) as referee:
        state = await chain.round_trip(referee, dict(t='init', rules=meta['rules'], seed=meta['seed'],
                                                     seats=meta['seats']))
        check(doc['FRAM'][0], state['frame'], 'FRAM[0]')
        events = doc['EVNT']
        offset = len(state['events'])
        check(events[:offset], state['events'], 'init EVNT')
        for turn, step in enumerate(steps):
            where = f'turn={turn}'
            hashes = [chain.observation_hash(chain.observation(turn, state['obsBySeat'][str(i)]))
                      for i in range(len(meta['seats']))]
            check(step['obsSha256'], hashes, f'{where} obsSha256')
            inputs = step['inputs']
            check(step['inputsSha256'], chain.digest(inputs), f'{where} inputsSha256')
            if not isinstance(inputs, list) or len(inputs) != len(hashes):
                raise ValueError(f'{where} inputs 席位数无效')
            for seat, action in enumerate(inputs):
                if action != {}:
                    check(action, chain.Seat.action(action), f'{where} inputs[{seat}]')
            state = await chain.round_trip(referee, dict(t='step', actions=dict(enumerate(inputs))))
            seats = {k: {'effectiveAction': v} for k, v in state['effectiveActions'].items()}
            check(doc['ACTN'][turn], dict(turn=turn, seats=seats), f'{where} ACTN')
            check(doc['FRAM'][turn+1], state['frame'], f'{where} FRAM[{turn+1}]')
            end = offset + len(state['events'])
            check(events[offset:end], state['events'], f'{where} EVNT')
            offset = end
            check(state['done'], turn == len(steps)-1, f'{where} done')
        check(len(events), offset, 'EVNT 长度')
        # Process faults belong to the runner, not the physics simulation.
        result = dict(doc['RSLT'])
        result.pop('faults')
        check(result, dict(state['result'], turns=len(steps)), 'RSLT')
    return len(steps)


def main():
    parser = argparse.ArgumentParser(description='只启动本地链球裁判，逐回合核验 --audit 回放')
    parser.add_argument('replay', type=Path)
    args = parser.parse_args()
    try:
        turns = asyncio.run(verify(json.loads(args.replay.read_bytes())))
    except (ValueError, KeyError, TypeError, IndexError, AttributeError, OSError, RuntimeError,
            subprocess.SubprocessError) as exc:
        parser.exit(1, f'核验失败：{exc}\n')
    print(f'链球核验通过，共 {turns} 回合（未重跑选手，未核验进程故障）')


if __name__ == '__main__':
    main()
