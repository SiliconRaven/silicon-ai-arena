"""Local Element Arena team matches: two to four sides of three seats. Only run trusted programs; this is not a sandbox."""
from __future__ import annotations

from collections import Counter
from dataclasses import dataclass
import json
from pathlib import Path

from arena import ROOT, chain_match, element_formation as formation, element_match
from arena.chain_match import map_options, maps, schedule  # noqa: F401  (part of what Game.runner offers)
from arena.element_match import PRACTICE, tally  # noqa: F401
from arena.element_signals import codebook, translate_signals

SIZE = 3
PLAYERS = 2, 4  # Sides per match. Every map has eight spawn points, enough for four corners.
VIEWER = '/element-teams-replay/viewer.html'
STYLES = {row['id']: row['name'] for row in PRACTICE}
COLORS = 8  # What the replay viewer has. A contestant team keeps its own, the others take what is left.


@dataclass(frozen=True)
class Seat:
    entrant: str
    label: str
    program: Path | str  # A bot.cpp, or the style of a practice bot.


@dataclass(frozen=True)
class Team:
    name: str
    seats: tuple[Seat, ...]
    formation: dict | None = None
    color: int | None = None

    @property
    def members(self):
        return [seat.label for seat in self.seats]


def _slot_program(folder, slot):
    """bot2.cpp and bot3.cpp are the programs of seats two and three. bot.cpp plays every seat without one of its own."""
    path = folder / f'bot{slot + 1}.cpp'
    if not slot or not path.is_file():
        path = folder / 'bot.cpp'
    if not path.is_file():
        raise ValueError(f'程序文件夹中缺少 bot.cpp：{folder}')
    return path


def _formation(game, path):
    if not path.is_file():
        return None
    try:
        data = formation.loads(path.read_text(encoding='utf-8'))
        docs = [json.loads((game.root / 'game' / name).read_text(encoding='utf-8')) for name in ('maps.json', 'modes.json')]
        return formation.validate(data, *docs, game.rules)
    except ValueError as exc:
        raise ValueError(f'阵型文件有误：{path}\n{exc}') from exc


def resolve(game, side, bot=None, name=''):
    """A side is a contestant team, `self`, or three seats. One seat alone plays all three."""
    parts = side.split(',') if isinstance(side, str) else side
    if not isinstance(parts, (list, tuple)) or not all(isinstance(part, str) for part in parts):
        raise ValueError('队伍格式不正确')
    parts = [part.strip() for part in parts if part.strip()]
    roster = {row['id']: row for row in game.competitors()}
    if len(parts) == 1 and parts[0] in roster:
        parts = [f"{parts[0]}/{m['id']}" for m in roster[parts[0]]['members']]
    elif len(parts) == 1:
        parts *= SIZE
    if len(parts) != SIZE:
        raise ValueError(f'每支队伍需要一个队伍 ID，或 {SIZE} 个逗号分隔的席位，收到：{side}')
    # A program is addressed as team/member. The bare member name means the first team that lists it.
    known = {}
    for tid, row in roster.items():
        for m in row['members']:
            entry = f"{tid}/{m['id']}", m['short'], game.root / 'entrants' / row['folder'] / m['id'] / 'bot.cpp'
            known[entry[0]] = entry
            known.setdefault(m['id'], entry)
    own = {'self': bot or game.root / 'workspace/my-bot'}
    seats, folders = [], []
    for slot, part in enumerate(parts):
        folder = None
        if part in STYLES:
            seat = Seat(f'bot:{part}', STYLES[part], part)
        elif part in known:
            entrant, label, program = known[part]
            if not program.is_file():
                raise ValueError(f'找不到 {label} 的 bot.cpp')
            seat = Seat(f'entrant:{entrant}', label, program)
        else:
            folder = Path(own.get(part, part)).expanduser().resolve()
            if folder == ROOT / 'my-bot' and not folder.exists():
                folder = game.root / 'workspace/my-bot'
            if not folder.is_dir():
                raise ValueError(f'席位须是选手 ID、陪练 ID、self 或程序文件夹，收到：{part}')
            seat = Seat('local:self' if part == 'self' else f'local:{folder.name}',
                        '我的程序' if part == 'self' else folder.name, _slot_program(folder, slot))
        seats.append(seat)
        folders.append(folder)
    # A formation belongs to its own three programs in their slot order, and to nobody else.
    for tid, row in roster.items():
        if [s.entrant for s in seats] == [f"entrant:{tid}/{m['id']}" for m in row['members']]:
            return Team(name or row['name'], tuple(seats), _formation(game, game.root / 'entrants' / row['folder'] / 'formation.json'),
                        row['color'])
    if folders[0] and len(set(folders)) == 1:
        return Team(name or ('我的队伍' if seats[0].entrant == 'local:self' else folders[0].name), tuple(seats),
                    _formation(game, folders[0] / 'formation.json'))
    alike = len({s.entrant for s in seats}) == 1
    return Team(name or (f'{seats[0].label}队' if alike else '混合队'), tuple(seats))


def lineup(game, sides, bot=None, names=None):
    """The sides of a match as (name, team), with names that differ."""
    if not isinstance(sides, (list, tuple)) or not PLAYERS[0] <= len(sides) <= PLAYERS[1]:
        raise ValueError(f'每局需要 {PLAYERS[0]}–{PLAYERS[1]} 支队伍')
    names = list(names or [])
    if any(not isinstance(name, str) for name in names):
        raise ValueError('队名格式不正确')
    teams, seen = [], Counter()
    for i, side in enumerate(sides):
        team = resolve(game, side, bot, names[i].strip() if i < len(names) else '')
        seen[team.name] += 1
        teams.append((team.name if seen[team.name] == 1 else f'{team.name} {seen[team.name]}', team))
    if len({name for name, _ in teams}) != len(teams):
        raise ValueError('队名必须互不相同')
    return teams


def prepare(root, teams):
    """The referee, and for every side its team, the commands of its seats and the captions of their signals."""
    programs = [(seat.label, seat.program) for _, team in teams for seat in team.seats]
    referee, commands = element_match.prepare(root, programs)
    books = [codebook((root / 'native/bot_sparring.cpp' if isinstance(p, str) else p).read_bytes()) for _, p in programs]
    return referee, [(team, commands[i*SIZE:(i+1)*SIZE], books[i*SIZE:(i+1)*SIZE]) for i, (_, team) in enumerate(teams)]


def _colors(teams):
    colors = [team.color if team.color not in [t.color for t in teams[:i]] else None for i, team in enumerate(teams)]
    spare = (c for c in range(COLORS) if c not in colors)
    return [next(spare) if c is None else c for c in colors]


def _labels(teams):
    """Seats that share a label are numbered: by slot within one team, by team and slot across teams."""
    counts = Counter(label for team in teams for label in team.members)
    return [label if counts[label] == 1 else
            f'{label} {slot+1}' if counts[label] == team.members.count(label) else f'{label} {i+1}-{slot+1}'
            for i, team in enumerate(teams) for slot, label in enumerate(team.members)]


def deploy(rules, teams, seed, order=None):
    """Which corner every side starts in, and the cells its formation picks there. As at the event, formations exist
    for two and four teams. With three teams the engine places everybody."""
    count = len(teams)
    if count not in (2, 4):
        return rules, [{}] * count
    order = order or formation.spawn_order(rules, seed)
    mode = 'v'.join([str(SIZE)] * count)
    cells = [formation.resolve(team.formation, rules, mode, spawn, seed) if team.formation else None
             for team, spawn in zip(teams, order)]
    rows = [dict(spawn=spawn, corner=formation.corners(count)[spawn], formationApplied=chosen is not None)
            for spawn, chosen in zip(order, cells)]
    return {**rules, 'deployment': {'order': order, 'cells': cells}}, rows


def describe(teams, names, base, field, seed, order=None):
    """The META of one match."""
    rules, rows = deploy(element_match.match_rules(base, field, len(teams), SIZE), teams, seed, order)
    labels, colors = _labels(teams), _colors(teams)
    seats = [dict(seat=t*SIZE+slot, team=t, entrant=seat.entrant, label=labels[t*SIZE+slot], teamName=names[t],
                  teamColor=colors[t], **rows[t])
             for t, team in enumerate(teams) for slot, seat in enumerate(team.seats)]
    return dict(proto=chain_match.PROTO, seed=seed, seats=seats, map=field['id'], mapName=field['name'], rules=rules)


async def run_match(setup, names, base, field, seed, order=None, *, audit=False):
    referee, sides = setup
    meta = describe([team for team, _, _ in sides], names, base, field, seed, order)
    commands = [command for _, group, _ in sides for command in group]
    doc = await chain_match.simulate((referee, commands), meta, element_match.Seat,
                                     audit=audit, game_id='element-teams', scorer=tally)
    translate_signals(doc, dict(enumerate(book for _, _, group in sides for book in group)))
    return doc
