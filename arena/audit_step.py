"""The aae-step-1 family shares one lockstep referee loop."""
import asyncio
from pathlib import Path

from arena import audit, chain_match as chain, element_match, element_formation as formation
from arena.audit import check


def local_meta(game, meta, seed):
    seats = meta['seats']
    names = [s['label'] for s in seats]
    if not all(isinstance(name, str) for name in names) or meta['map'] == 'all':
        raise ValueError('META 席位或地图无效')
    field, = chain.schedule(game.root, meta['map'])
    if game.id == 'chain':
        if not 2 <= len(names) <= 4:
            raise ValueError('META 席位数无效')
        return chain.match_meta(names, game.rules, field, seed)

    size = 3 if game.id == 'element-teams' else 1
    count, remainder = divmod(len(names), size)
    lo, hi = game.runner.PLAYERS
    if remainder or not lo <= count <= hi:
        raise ValueError('META 队伍数无效')
    for i, row in enumerate(seats):
        check(row['seat'], i, 'META.seat')
        check(row['team'], i // size, 'META.team')
    rules = element_match.match_rules(game.rules, field, count, size)
    if size == 3 and count in (2, 4):
        deployment = meta['rules']['deployment']
        order = formation.spawn_order(rules, seed)
        check(deployment['order'], order, 'META.deployment.order')
        cells = deployment['cells']
        check(len(cells), count, 'META.deployment.cells')
        for team, chosen in enumerate(cells):
            corner = formation.corners(count)[order[team]]
            for row in seats[team*size:(team+1)*size]:
                check(row['spawn'], order[team], 'META.spawn')
                check(row['corner'], corner, 'META.corner')
                check(row['formationApplied'], chosen is not None, 'META.formationApplied')
            if chosen is not None:
                formation._check_cells(field, count, size, corner, chosen, 'META.deployment.cells')
        rules['deployment'] = dict(order=order, cells=cells)
    return dict(proto=chain.PROTO, seed=seed, seats=seats, map=field['id'], mapName=field['name'], rules=rules)


def engine_events(doc):
    # Team signal captions are added by the viewer adapter from program comments.
    return [{k: v for k, v in event.items() if k not in ('text', 'textSource')}
            if event.get('type') == 'team_signal' else event for event in doc['EVNT']]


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


async def verify(game, doc, seed, allow_different):
    trace, meta = doc['AUDIT'], doc['META']
    check(doc['schema'], 'aae.replay/1', 'schema')
    check(trace['metaSha256'], audit.digest(meta), 'META.sha256')
    local = local_meta(game, meta, seed)
    check(meta, local, 'META')
    steps = trace['steps']
    if len(steps) > local['rules']['match']['max_ticks']:
        raise ValueError('AUDIT.steps 长度无效')
    check(len(doc['ACTN']), len(steps), 'ACTN 长度')
    check(doc['RSLT']['turns'], len(steps), 'RSLT.turns')
    faults = doc['RSLT']['faults']
    stops = fault_turns(faults, len(meta['seats']), len(steps))
    check(trace['faultsSha256'], audit.digest(faults), 'RSLT.faultsSha256')
    seat_type = chain.Seat if game.id == 'chain' else element_match.Seat

    def packet_hash(packet):
        return audit.sha(seat_type.encode(packet))

    check(trace['initSha256'], [packet_hash(chain.player_init(local, i)) for i in range(len(stops))],
          'initSha256')
    exe, _ = chain.prepare(game.root, [])
    audit.identity(trace, audit.sha(Path(exe).read_bytes()), allow_different)
    async with chain.process([exe], limit=2**20) as referee:
        state = await chain.round_trip(referee, dict(t='init', rules=local['rules'], seed=seed,
                                                     seats=local['seats']))
        check(state['done'], False, 'init done')
        check(doc['FRAM'][0], state['frame'], 'FRAM[0]')
        events = engine_events(doc)
        offset = len(state['events'])
        check(events[:offset], state['events'], 'init EVNT')
        for turn, step in enumerate(steps):
            where = f'turn={turn}'
            inputs = audit.inputs_at(step, turn, len(stops))
            obs = state['obsBySeat']
            hashes = [packet_hash(chain.observation(turn, obs[str(i)])) if turn <= stop else None
                      for i, stop in enumerate(stops)]
            check(step['obsSha256'], hashes, f'{where} obsSha256')
            for seat, action in enumerate(inputs):
                path = f'{where} inputs[{seat}]'
                if not isinstance(action, dict):
                    raise ValueError(f'{path} 动作无效')
                try:
                    expected = {} if turn >= stops[seat] else seat_type.action(action)
                except ValueError as exc:
                    raise ValueError(f'{path} 动作无效') from exc
                check(action, expected, path)
            state = await chain.round_trip(referee, dict(t='step', actions=dict(enumerate(inputs))))
            seats = {k: {'effectiveAction': v} for k, v in state['effectiveActions'].items()}
            check(doc['ACTN'][turn], dict(turn=turn, seats=seats), f'{where} ACTN')
            audit.transition(doc, turn, state['frame'], state['done'])
            end = offset + len(state['events'])
            check(events[offset:end], state['events'], f'{where} EVNT')
            offset = end
        check(len(events), offset, 'EVNT 长度')
        check(doc['RSLT'], dict(state['result'], turns=len(steps), faults=doc['RSLT']['faults']), 'RSLT')
        # A terminal packet alone does not certify a clean referee exit.
        referee.stdin.write(chain.encode(dict(t='end')))
        extra, _ = await asyncio.wait_for(referee.communicate(), timeout=10)
        if referee.returncode or extra:
            raise ValueError('裁判在终局后异常退出或输出多余数据')
    return game.runner.tally(doc)
