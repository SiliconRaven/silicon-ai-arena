"""Local Element Arena matches. Only run trusted programs; this is not a sandbox."""
from __future__ import annotations

import hashlib
import json

from arena import chain_match
from arena.chain_match import map_options, maps, schedule  # noqa: F401  (part of what Game.runner offers)

PRACTICE = [
    {'id': 'starter', 'name': '新手', 'version': 'starter'},
    {'id': 'pyro', 'name': '纵火犯', 'version': 'pyro'},
    {'id': 'storm', 'name': '雷雨', 'version': 'storm'},
    {'id': 'sage', 'name': '元素大师', 'version': 'sage'},
]
PLAYERS = 2, 8  # The engine needs two sides, and every map has eight spawn points.
VIEWER = '/element-replay/viewer.html'


def encode(packet):
    """One line exactly as the event wrote it: sorted keys and plain UTF-8."""
    return json.dumps(packet, ensure_ascii=False, separators=(',', ':'), sort_keys=True,
                      allow_nan=False).encode() + b'\n'


class Seat(chain_match.Seat):
    encode = staticmethod(encode)
    end_reason = 'match_end'

    @staticmethod
    def action(act):
        encode(act)  # Refuses NaN, Infinity and half a surrogate pair. The referee judges everything else.
        return act


def only_bot_cpp(folder, cache):
    """The event took bot.cpp and nothing else, so other workspace files neither help nor trigger a rebuild.
    `folder` may also name the source file itself."""
    path = folder if folder.suffix == '.cpp' else folder / 'bot.cpp'
    if not path.is_file():
        raise ValueError(f'程序文件夹中缺少 bot.cpp：{folder}')
    source = path.read_bytes()
    staged = cache / 'source' / hashlib.sha256(source).hexdigest()[:16] / 'bot.cpp'
    if not staged.is_file() or staged.read_bytes() != source:
        staged.parent.mkdir(parents=True, exist_ok=True)
        staged.write_bytes(source)
    return staged.parent


def prepare(root, bots):
    return chain_match.prepare(root, bots, stage=only_bot_cpp)


def match_rules(base, field, count, size=1):
    """The rules object of one match: the season's rules, how many sides of how many seats, and the map."""
    return {**base, 'teams': {**base['teams'], 'count': count, 'size': size}, 'map': field}


async def run_match(setup, names, base, field, seed, *, audit=False):
    rules = match_rules(base, field, len(names))
    seats = [dict(seat=i, team=i, label=name) for i, name in enumerate(names)]
    meta = dict(proto=chain_match.PROTO, seed=seed, seats=seats, map=field['id'], mapName=field['name'], rules=rules)
    return await chain_match.simulate(setup, meta, Seat, audit=audit, game_id='element', scorer=tally)


def tally(doc):
    """Scores, knock-outs and places of one match, by side. Scoring is the event's fair-share@1.0."""
    points, size = doc['META']['rules']['score'], doc['META']['rules']['teams']['size']
    kills = next(e['kills'] for e in reversed(doc['EVNT']) if e['type'] == 'match_end')
    n = len(kills)
    places = [doc['RSLT']['ranks'].index(k)+1 for k in range(n)]
    scores = [round((points['place_points']*(n-p) + points['kill_points']*n*k/size) / (n-1), 4)
              for p, k in zip(places, kills)]
    return dict(scores=scores, kills=kills, ranks=places)
