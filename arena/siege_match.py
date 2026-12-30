"""Local AI Siege matches: one side defends a base, the other attacks it. Only run trusted programs; this is not a sandbox.

A hand-in is a folder with bot.cpp, one base per map (bases/<map>.json) and deployments (deploys/). Matches come in
pairs on one map: after the first half the two sides swap.
"""
from __future__ import annotations

from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
from fractions import Fraction
import hashlib
import json
import os
from pathlib import Path
import uuid

from arena import ROOT, native_match, siege_runner
from arena.chain_match import map_options, maps, schedule  # noqa: F401  (part of what Game.runner offers)

PRACTICE = [
    {'id': 'starter', 'name': '新兵', 'version': 'starter'},
    {'id': 'skyhammer', 'name': '天锤', 'version': 'skyhammer'},
    {'id': 'marshal', 'name': '元帅', 'version': 'marshal'},
    {'id': 'bulwark', 'name': '铁壁', 'version': 'bulwark'},
]
PLAYERS = 2, 2
VIEWER = '/siege-replay/viewer.html'
SOURCES = {'.cpp', '.hpp', '.h'}
PLANS = {'defense': ('bases', '基地方案'), 'attack': ('deploys', '派兵方案')}
STATIC = ('-static',) if os.name == 'nt' else ()  # As at the event. Every unit is a process, and this starts faster.


@dataclass(frozen=True)
class Side:
    name: str
    id: str  # What the other side's deployment against this one is called: deploys/<map>/<id>.json
    units: str
    planner: tuple = ()  # A practice bot plans for itself. Everybody else hands in files.
    folder: Path | None = None


def sources(folder):
    """What the event compiled: the top-level .cpp files, with headers beside them or in include/."""
    if not (folder / 'bot.cpp').is_file():
        raise ValueError(f'程序文件夹中缺少 bot.cpp：{folder}')
    paths = [p for part in (folder, folder / 'include') if part.is_dir() for p in part.rglob('*')
             if p.is_file() and p.suffix in SOURCES and (part != folder or p.parent == folder)]
    return {p.relative_to(folder).as_posix(): p.read_bytes() for p in sorted(paths)}


def stage(folder, cache):
    """Copy the sources alone, so that a changed plan does not trigger a rebuild."""
    files = sources(folder)
    digest = hashlib.sha256()
    for name, data in files.items():
        digest.update(name.encode() + b'\0' + data + b'\0')
    staged = cache / 'source' / digest.hexdigest()[:16]
    for name, data in files.items():
        path = staged / name
        if not path.is_file() or path.read_bytes() != data:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
    return staged


def prepare(root, bots):
    """Compile the referee, the unit host and every program once. Returns what run_match needs: tools and sides."""
    native = root / 'native'
    cache = ROOT / 'output/cache/siege'

    def build(folder, entry=None, extra=()):
        return str(native_match.build_program(folder, cache, include=native / 'include', entry=entry, extra=(*STATIC, *extra)))

    with ThreadPoolExecutor(4) as pool:
        tools = [pool.submit(build, native, 'referee.cpp'), pool.submit(build, native, 'unit_host.cpp', ('-pthread',))]
        sparring = pool.submit(build, native, 'bot_sparring.cpp') if any(isinstance(p, str) for _, p in bots) else None
        builds = [sparring if isinstance(p, str) else pool.submit(build, stage(p, cache), extra=('-Iinclude',))
                  for _, p in bots]
        sides = []
        for (name, program), job in zip(bots, builds):
            try:
                exe = job.result()
            except native_match.CompileError as exc:
                raise native_match.CompileError(f'{name} 编译失败\n{exc}') from exc
            sides.append(Side(name, program, exe, planner=(exe, '--style', program)) if isinstance(program, str)
                         else Side(name, program.name, exe, folder=program))
        return (*(t.result() for t in tools), root), sides


def find_plan(root, side, role, map_id, opponent):
    """The plan file a hand-in plays on this map, and a note when it had to be replaced."""
    folder, kind = PLANS[role]
    exact = f'{folder}/{map_id}.json' if role == 'defense' else f'{folder}/{map_id}/{opponent.id}.json'
    options = [(side.folder / exact, '')]
    if role == 'attack':
        # One deployment for everybody is fine too. A contestant's is written against one base, so borrow another one.
        options.append((side.folder / folder / f'{map_id}.json', ''))
        options += [(path, f'{side.name}没有针对{opponent.name}的派兵方案，借用 {folder}/{map_id}/{path.name}')
                    for path in sorted((side.folder / folder / map_id).glob('*.json'))]
    options.append((root / 'workspace/baseline' / folder / f'{map_id}.json', f'{side.name}缺少{kind} {folder}/{map_id}.json，用起步方案补上'))
    path, note = next((path, note) for path, note in options if path.is_file())
    try:
        if not isinstance(json.loads(path.read_text(encoding='utf-8')), dict):
            raise ValueError('方案要写成一个 JSON 对象')
    except ValueError as exc:
        raise ValueError(f'方案文件有误：{path}\n{exc}') from exc
    return path.resolve(), note


async def run_match(setup, names, base, field, seed):
    """One half: the first side holds its base on this map against the second. Returns the replay document."""
    (referee, host, root), (defender, attacker) = setup
    rules = {**base, 'map': field}
    sides, seats, commands, notes = [], [], [], []
    for seat, role in enumerate(rules['match']['roles']):
        side, other = (defender, attacker) if role == 'defense' else (attacker, defender)
        sides.append(side)
        plan = None
        if side.folder:
            plan, note = find_plan(root, side, role, field['id'], other)
            notes += [note] if note else []
        commands.append(siege_runner.host_command(host, side.units, plan=plan, planner=side.planner, rules=rules))
        seats.append(dict(seat=seat, team=0 if role == 'defense' else 1, entrant=side.id, character=None,
                          label=f"{side.name} · {'守' if role == 'defense' else '攻'}"))
    doc = await siege_runner.run_match(referee, commands, seats=seats, rules=rules, seed=seed,
                                       match_id=f"{field['id']}-s{seed}")
    notes += [f'{side.name}有 {n} 次兵或炮塔的决策没按时回答' for side, n in zip(sides, ending(doc)['missed']) if n]
    doc['META']['notes'] = notes
    return doc


def ending(doc):
    return next(e for e in doc['EVNT'] if e['type'] == 'match_end')


def tally(doc):
    """Defender first, as in run_match. The referee scores by the event's siege-percent@1: both add up to 100."""
    end = ending(doc)
    return dict(scores=[end['defenseScore'], end['attackScore']], outcome=describe(doc), notes=doc['META']['notes'])


def standing(attack, defense):
    """Both means and the total, their average. Each is rounded once, exact ties going to the even digit. While only
    one role has been played, its mean is the total."""
    means = [Fraction(sum(round(s * 1000) for s in scores), 1000 * len(scores)) if scores else None
             for scores in (attack, defense)]
    played = [m for m in means if m is not None]
    rounded = [None if m is None else round(m * 100) / 100 for m in (*means, sum(played) / len(played) if played else 0)]
    return dict(score=rounded[2], attack=rounded[0], defense=rounded[1])


def describe(doc):
    """What became of the core, in one line."""
    end = ending(doc)
    if end['breachTick'] >= 0:
        return f"{end['breachTick'] / doc['FRAM'][0]['tickRate']:.1f} 秒打穿主堡"
    return f"主堡守住，剩 {end['coreHp']}/{end['coreMaxHp']} 血"


async def play(bots, count, seed, progress, on_match, game, map_id):
    """Run a series of halves. Every map is played twice in a row, the second time with the sides swapped."""
    fields = schedule(game.root, map_id)
    names = [name for name, _ in bots]
    halves = [dict(attack=[], defense=[]) for _ in names]
    faults = [0] * len(names)
    matches = []
    out = ROOT / 'output' / uuid.uuid4().hex

    def totals():
        return [dict(name=name, **standing(**own), faults=broken) for name, own, broken in zip(names, halves, faults)]

    def snapshot(status):
        return dict(status=status, game=game.id, mode=game.mode, game_title=game.title, games=count,
                    completed=len(matches), output=out.name, totals=totals())

    progress(snapshot('running'))
    tools, sides = prepare(game.root, bots)
    out.mkdir(parents=True)
    for i in range(count):
        field = fields[i // 2 % len(fields)]
        order = (0, 1) if i % 2 == 0 else (1, 0)
        doc = await run_match((tools, [sides[bot] for bot in order]), names, game.rules, field, seed + i)
        half = tally(doc)
        for bot, role, score in zip(order, ('defense', 'attack'), half['scores']):
            halves[bot][role].append(score)
        for fault in doc['RSLT']['faults']:
            faults[order[doc['META']['seats'][fault['seat']]['team']]] += 1
        path = out / f'{i+1:04}.json'
        path.write_text(json.dumps(doc, ensure_ascii=False, separators=(',', ':')), encoding='utf-8')
        match = dict(number=i+1, seed=seed+i, map=field['id'], map_name=field['name'], defender=names[order[0]],
                     attacker=names[order[1]], defense=half['scores'][0], attack=half['scores'][1],
                     outcome=half['outcome'], notes=half['notes'],
                     faults=[{**f, 'name': names[order[doc['META']['seats'][f['seat']]['team']]]} for f in doc['RSLT']['faults']],
                     replay=f'{VIEWER}?replay=/output/{out.name}/{path.name}')
        matches.append(match)
        on_match(match)
        progress(snapshot('running'))
    final = snapshot('done')
    (out / 'summary.json').write_text(json.dumps({**final, 'matches': matches}, ensure_ascii=False, indent=2),
                                      encoding='utf-8')
    progress(final)
    return final
