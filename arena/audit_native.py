"""Adapt supervised records; replay through the same C++ Engine without any worker."""
import json
import os
from pathlib import Path
import subprocess
import tempfile

from arena import ROOT, audit, mech_match, native_match
from arena.audit import check


def driver(game):
    # Both the source and the namespace are selected locally, never from the trace.
    name = game.id
    if name not in ('knockback', 'smash', 'mech'):
        raise ValueError('未知原生引擎')
    source = Path(__file__).with_suffix('.cpp').read_bytes()
    prefix = f'#define AAE_ENGINE {name}\n'
    if name == 'knockback':
        prefix += '#define AAE_PYTHON_JSON\n'
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        (folder / 'audit.cpp').write_bytes(prefix.encode() + source)
        return native_match.build_program(folder, ROOT / 'output/cache' / name,
                                          include=game.root / 'native/include', entry='audit.cpp')


def meta(header):
    return {k: v for k, v in header.items() if k not in
            ('started_utc', 'finished_utc', 'local_programs', 'skinKeys', 'mech_names')}


def tally(result):
    return dict(scores=result['score'], ranks=result['rank'], kills=result['kills'])


def capture(doc, records, referee):
    header = doc['header']
    name = header['game']
    trace = audit.begin(name, header['seed'], audit.sha(Path(referee).read_bytes()), meta(header))
    for index, row in enumerate(records):
        check(row['turn'], index + 1, f'turn={index} records.turn')
        observations, inputs, orders = [], [], []
        for entry in row['seats']:
            observations.append(entry['obs_sha256'] if entry else None)
            orders.append(entry['orders'] if entry else {})
            if entry is None:
                inputs.append(None)
                continue
            status = entry['status']
            if status == 'ok' and entry.get('error') is not None:
                status = 'program_error'
            # Knockback normalizes vectors in decode. Re-decoding a unit vector can change
            # its low bits. Only retain the accepted order, never raw replies or stderr.
            order = entry['orders']
            if name == 'knockback' and status == 'ok':
                order = json.loads(entry['raw']).get('order')
            inputs.append(dict(status=status, order=order))
        audit.record(trace, observations, inputs, ordersSha256=audit.digest(orders),
                     faults=row['faults'], stateSha256=row['state_sha256'])
    for faults in doc['result']['faults']:
        for fault in faults:
            fault['problem'] = fault['problem'].split(':', 1)[0]
    trace['settlement'] = tally(doc['result'])
    doc['AUDIT'] = trace


def build_referee(game):
    if game.id == 'mech':
        flags = ('-pthread', '-lshell32') if os.name == 'nt' else ('-pthread',)
        return mech_match.compile_sources(game.root / 'native', ['step_referee.cpp'], 'step_referee', flags)
    return native_match.build_trusted(ROOT / 'output/cache' / game.id, game.root / 'native')['step_referee']


async def verify(game, doc, seed, allow_different):
    h, trace = doc['header'], doc['AUDIT']
    check(trace['metaSha256'], audit.digest(meta(h)), 'header.sha256')
    check(h['game'], game.id, 'header.game')
    check(h['schema_version'], trace['protocol'], 'header.schema_version')
    check(h['seed'], seed, 'header.seed')
    check(h['rules_version'], game.rules['version'], 'header.rules_version')
    encoding = 'sorted-python-json' if game.id == 'knockback' else 'sorted-json'
    check(h['observation_encoding'], encoding, 'header.observation_encoding')
    steps, subs = trace['steps'], h['submissions']
    count = len(subs)
    rules = game.rules
    if (not isinstance(subs, list) or len(steps) > rules['max_turns']
            or not rules.get('min_players', 4) <= count <= rules.get('max_players', 4)):
        raise ValueError('原生回合或席位数无效')
    check(h['sandbox'], 'supervised-experimental', 'header.sandbox')
    check(h['invalid'], [None] * count, 'header.invalid')
    for sub in subs:
        check(sub['program'], 'native-command', 'header.submissions.program')
    history = [[] for _ in subs]
    inputs = [step.get('inputs') if isinstance(step, dict) else None for step in steps]
    audit.identity(trace, audit.sha(build_referee(game).read_bytes()), allow_different)
    request = dict(rules=rules, submissions=subs, seed=seed, inputs=inputs)
    run = subprocess.run([driver(game)], input=json.dumps(request, allow_nan=False).encode(),
                         capture_output=True, timeout=120)
    # Consume the valid prefix first. A later invalid action must not mask an earlier divergence.
    lines = iter(run.stdout.splitlines())

    def read():
        line = next(lines, None)
        if line is None:
            raise ValueError(run.stderr.decode('utf8', 'replace')[:120] or '原生重模拟输出不完整')
        return json.loads(line)

    actual = read()
    for key, value in actual['header'].items():
        check(h[key], value, 'header.' + key)
    check(h['state_sha256'], actual['stateSha256'], 'init stateSha256')
    check(doc['frames'][0], actual['frame'], 'frames[0]')
    for turn, stored in enumerate(steps):
        row = audit.inputs_at(stored, turn, count)
        for seat, entry in enumerate(row):
            if entry is None:
                continue
            if not isinstance(entry, dict) or entry.keys() != {'status', 'order'}:
                raise ValueError(f'turn={turn} inputs[{seat}] 格式无效')
            status = entry['status']
            if status not in ('ok', 'bad_answer', 'exited', 'timeout', 'program_error'):
                raise ValueError(f'turn={turn} inputs[{seat}].status 无效')
            if status != 'ok':
                check(entry['order'], {}, f'turn={turn} inputs[{seat}].order')
                if status != 'program_error':
                    history[seat].append(dict(turn=turn+1, problem=status))
        replayed = read()
        where = f'turn={turn}'
        if game.id != 'knockback':
            check([item['order'] if item else {} for item in row], replayed['orders'], where + ' orders')
        for key in ('obsSha256', 'faults', 'stateSha256'):
            check(stored[key], replayed[key], f'{where} {key}')
        check(stored['ordersSha256'], audit.digest(replayed['orders']), f'{where} ordersSha256')
        audit.transition(doc, turn, replayed['frame'], replayed['done'])
    result = dict(read(), faults=history)
    check(doc['result'], result, 'result')
    if run.returncode or next(lines, None) is not None:
        raise ValueError('原生重模拟异常结束')
    return tally(result)
