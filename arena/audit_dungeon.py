"""Replay decoded squad commands in process; no user program is loaded."""
from importlib import import_module
import json

from arena import audit, public_match
from arena.audit import check


def fingerprint():
    root = public_match.DUNGEON.root
    files = ['runner.py', 'game/engine.py', 'game/mapgen.py', 'game/sight.py', 'game/zone.py']
    return audit.digest({f: audit.sha((root / f).read_bytes()) for f in files})


def begin(header):
    return audit.begin('dungeon', header['seed'], fingerprint(), header)


def squads(header):
    # Reuse the public roster. Program names are observation data only, never file paths.
    roster = header['roster']
    for seat in range(header['players']):
        robots = sorted((unit for unit in roster.values() if unit['owner'] == seat and unit['slot'] is not None),
                        key=lambda unit: unit['slot'])
        yield dict(avatar=roster[f'{seat}-avatar']['program'],
                   robots=[{k: unit[k] for k in ('kind', 'program', 'upgrades')} for unit in robots])


def as_json(value):
    return json.loads(json.dumps(value, allow_nan=False))


async def verify(game, doc, seed, allow_different):
    engine = import_module('games.ai-dungeon.game.engine')
    h, trace = doc['header'], doc['AUDIT']
    audit.identity(trace, fingerprint(), allow_different)
    check(trace['metaSha256'], audit.digest(h), 'header.sha256')
    rules = engine.load_rules()
    count = h['players']
    if (type(count) is not int or not rules['min_players'] <= count <= rules['max_players']
            or len(trace['steps']) > rules['max_turns']):
        raise ValueError('小队数或回合数无效')
    teams = list(squads(h))
    if any(engine.squad_problem(s, rules) for s in teams):
        raise ValueError('小队配置无效')
    sim = engine.Game(teams, seed, rules)
    check(h, as_json(dict(sim.header(), rules=rules, names=h['names'], programs=h['programs'])), 'header')
    check(doc['frames'][0], as_json(dict(sim.frame(), turn=0, events=[])), 'frames[0]')
    strikes = [0] * count
    for turn, step in enumerate(trace['steps']):
        where = f'turn={turn}'
        inputs = audit.inputs_at(step, turn, count)
        orders, hashes, faults = [], [], []
        for seat, item in enumerate(inputs):
            path = f'{where} inputs[{seat}]'
            if sim.out_turn[seat] is not None:
                check(item, None, path)
                hashes.append(None)
                orders.append({})
                continue
            hashes.append(audit.sha(sim.encode(seat).encode()))
            if not isinstance(item, dict) or item.keys() != {'status', 'orders'}:
                raise ValueError(f'{path} 格式无效')
            if item['status'] == 'fault':
                check(item['orders'], {}, path)
                strikes[seat] += 1  # Dungeon strikes are cumulative, unlike the supervised games.
                if strikes[seat] >= rules['max_strikes']:
                    faults.append(seat)
                orders.append({})
            else:
                check(item['status'], 'ok', path)
                wanted = item['orders']
                reply = dict(turn=sim.turn, orders={k: v for k, v in wanted.items() if 'error' not in v},
                             errors={k: 'program_error' for k, v in wanted.items() if 'error' in v})
                try:
                    decoded = sim.decode(seat, json.dumps(reply))
                except (TypeError, ValueError) as exc:
                    raise ValueError(f'{path} 小队指令无效') from exc
                check(wanted, decoded, path)
                orders.append(decoded)
        check(step['obsSha256'], hashes, where + ' obsSha256')
        check(step['faults'], faults, where + ' faults')
        frame = sim.step(orders, faults)
        audit.transition(doc, turn, as_json(frame), sim.done)
        check(step['stateSha256'], sim.state_sha256(), where + ' stateSha256')
    check(doc['result'], as_json(sim.result()), 'result')
    return import_module('games.ai-dungeon.runner').tally(doc)
