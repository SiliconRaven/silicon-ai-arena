"""Shared team formations. Only the standard library is needed in a player pack.

Use loads followed by validate for a whole file, or merge for a partial edit.
Both use the full maps.json, modes.json and rules.json documents. For a match,
resolve and default_cells use the compiled rules with teams and map populated.
Team indices here always refer to physical spawn order, before seat shuffling.
"""
import json
from copy import deepcopy

CORNERS = ("NW", "NE", "SE", "SW")
GROUND = ".,"


def _unique(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"duplicate formation key {key!r}")
        result[key] = value
    return result


def _invalid_constant(token):
    raise ValueError(f"invalid JSON number {token}")


def loads(text):
    """Decode JSON without silently accepting duplicate keys."""
    try:
        return json.loads(text, object_pairs_hook=_unique, parse_constant=_invalid_constant)
    except RecursionError as exc:
        raise ValueError("formation JSON is too deeply nested") from exc


def corners(count):
    """Names of the physical spawn positions for corner-based team games."""
    if count not in (2, 4):
        raise ValueError(f"no corner layout for {count} teams")
    return CORNERS[::4 // count]


def opening_keys(rules):
    """Match the increasing bit masks in Rules::opening, not lexicographic order."""
    pool = [slot[0] for slot in rules["player"]["start_slots"]]
    draw = min(len(pool), rules["player"]["start_draw"])
    return ["+".join(name for i, name in enumerate(pool) if mask & (1 << i))
            for mask in range(1 << len(pool)) if mask.bit_count() == draw]


def opening_key(rules, seed):
    keys = opening_keys(rules)
    return keys[seed % len(keys)]


def spawn_order(rules: dict, seed: int) -> list[int]:
    """Physical spawn by team. Keep in sync with engine.hpp, including old rule files."""
    if "deployment" in rules:
        return rules["deployment"]["order"]
    teams = rules["teams"]
    count = int(teams["count"])
    offset = 0
    if teams.get("shuffle_spawns") and int(teams["size"]) > 1 and count in (2, 4):
        cycle, opening = divmod(seed, len(opening_keys(rules)))
        offset = cycle + opening + sum(rules["map"]["id"].encode("utf-8"))
    return [(t + offset) % count for t in range(count)]


def layout(mode, modes):
    if mode in modes["modes"]:
        teams = modes["modes"][mode]["teams"]
        return teams["count"], teams["size"]
    sizes = mode.split("v")
    if len(set(sizes)) != 1 or not sizes[0].isdecimal():
        raise ValueError(f"unknown team layout {mode!r}")
    return len(sizes), int(sizes[0])


def _rotate(board, cells, corner):
    """Rotate a NW template clockwise about the map center in screen coordinates."""
    for _ in range(CORNERS.index(corner)):
        cells = [[board["h"] - 1 - y, x] for x, y in cells]
    return cells


def _check_cells(board, count, size, key, cells, path):
    if not isinstance(cells, list) or len(cells) != size:
        raise ValueError(f"{path}: expected {size} cells in slot order")
    for slot, xy in enumerate(cells):
        if not isinstance(xy, list) or len(xy) != 2 or any(type(n) is not int for n in xy):
            raise ValueError(f"{path}[{slot}]: expected integer [x,y]")
    if len(set(map(tuple, cells))) != size:
        raise ValueError(f"{path}: overlapping cells")
    if key == "default" and board["w"] != board["h"]:
        raise ValueError(f"{path}: rotation requires a square map")
    for team, corner in enumerate(corners(count)):
        if key not in ("default", corner):
            continue
        anchors = board["anchors"]
        ax, ay = anchors[team * len(anchors) // count]
        placed = _rotate(board, cells, corner) if key == "default" else cells
        for slot, (x, y) in enumerate(placed):
            if not (0 <= x < board["w"] and 0 <= y < board["h"] and abs(x - ax) <= 1 and abs(y - ay) <= 1):
                raise ValueError(f"{path}[{slot}]: ({x},{y}) outside {corner} 3x3 around ({ax},{ay})")
            if board["rows"][y][x] not in GROUND:
                raise ValueError(f"{path}[{slot}]: ({x},{y}) in {corner} must be floor or grass")


def _apply(result, changes, maps, modes, rules, patch):
    """Walk only known paths, including deletions, pruning empty parents."""
    openings = opening_keys(rules)

    def visit(target, node, path):
        label = ".".join(("formation", *path))
        if not isinstance(node, dict) or (path and not node):
            raise ValueError(f"{label}: expected a nonempty object")
        if not path:
            allowed = maps["maps"]
        elif len(path) == 1:
            allowed = modes["event"]["modes"]
        elif len(path) == 3:
            allowed = openings
        else:
            count, size = layout(path[1], modes)
            if size < 2:
                raise ValueError(f"{label}: team mode required")
            allowed = (*corners(count), "default")
            if len(path) == 2:
                allowed += ("openings",)
        for key, value in node.items():
            if key not in allowed:
                raise ValueError(f"{label}: unknown key {key!r}, expected {', '.join(allowed)}")
            if patch and value is None:
                target.pop(key, None)
            elif len(path) == 4 or (len(path) == 2 and key != "openings"):
                _check_cells(maps["maps"][path[0]], count, size, key, value, f"{label}.{key}")
                target[key] = deepcopy(value)
            else:
                child = target.setdefault(key, {})
                visit(child, value, (*path, key))
                if not child:
                    del target[key]

    visit(result, changes, ())
    return result


def validate(data, maps, modes, rules):
    """Return an independent validated formation. An empty root selects stock spawns."""
    return _apply({}, data, maps, modes, rules, False)


def merge(data, patch, maps, modes, rules):
    """Replace whole slot arrays and delete null entries without mutating either input."""
    return _apply(validate(data, maps, modes, rules), patch, maps, modes, rules, True)


def resolve(data, rules, mode, team, seed):
    """Resolve a validated file for a physical team position. None keeps engine spawns."""
    board = rules["map"]
    base = data.get(board["id"], {}).get(mode)
    if not base:
        return None
    count, size = rules["teams"]["count"], rules["teams"]["size"]
    if not 0 <= team < count:
        raise ValueError(f"invalid physical team index {team}")
    corner = corners(count)[team]
    special = base.get("openings", {}).get(opening_key(rules, seed), {})
    for layer in (special, base):
        for key in (corner, "default"):
            if key in layer:
                cells = layer[key]
                _check_cells(board, count, size, key, cells, f"{board['id']}.{mode}.{key}")
                return deepcopy(_rotate(board, cells, corner) if key == "default" else cells)
    return None


def default_cells(rules, team):
    """Preview engine.hpp spawn_cells, including cells occupied by earlier teams."""
    board = rules["map"]
    count, size = rules["teams"]["count"], rules["teams"]["size"]
    if not 0 <= team < count:
        raise ValueError(f"invalid physical team index {team}")
    anchors = board["anchors"]
    steps = ((0, -1), (1, 0), (0, 1), (-1, 0))
    taken = set()
    for index in range(team + 1):
        at = index * len(anchors) // count
        turn = at * 4 // len(anchors)
        queue = [tuple(anchors[at])]
        seen = set(queue)
        cells = []
        for x, y in queue:
            if board["rows"][y][x] in GROUND and (x, y) not in taken:
                cells.append([x, y])
                taken.add((x, y))
                if len(cells) == size:
                    break
            for dx, dy in steps[turn:] + steps[:turn]:
                nx, ny = x + dx, y + dy
                if (nx, ny) in seen or not (0 <= nx < board["w"] and 0 <= ny < board["h"]):
                    continue
                if board["rows"][ny][nx] in GROUND:
                    seen.add((nx, ny))
                    queue.append((nx, ny))
        if len(cells) != size:
            raise ValueError("map: not enough spawn cells")
    return cells
