"""复算击退擂台。全明星大乱斗沿用同一套按人数分档、按地图重采样的计分规则。"""
from collections import Counter, defaultdict
from dataclasses import dataclass, field
import gzip
import hashlib
from itertools import combinations
import json
import math
from pathlib import Path
import random

from arena import ROOT

DATA = ROOT / "results/ledgers/knockback"
STANDINGS_SHA256 = "1ae771adcd895dc719ee235bc907466830feea8f0a5c85d5f0ff4a6f0e9cfba9"


def _checked(path, digest):
    raw = path.read_bytes()
    if hashlib.sha256(raw).hexdigest() != digest:
        raise ValueError(f"{path.name} 的 SHA-256 校验失败")
    return raw


def _check_match(row, players, sizes):
    seats = row["seats"]
    n = len(seats)
    code = f"{n}p-{row['map']:03}-{row['group']:02}-{row['rotation']}"
    if row["id"] != code or n not in sizes or len(set(seats)) != n or not players.issuperset(seats):
        raise ValueError(f"{code} 场次或选手错误")
    for field_name in ("ranks", "kills", "scores", "faults", "program_errors"):
        values = row[field_name]
        if len(values) != n or any(type(v) is not int or v < 0 for v in values):
            raise ValueError(f"{code} 的 {field_name} 数据无效")
    ranks = row["ranks"]
    if sorted(ranks) != list(range(1, n + 1)) or row["winner"] != seats[ranks.index(1)]:
        raise ValueError(f"{code} 名次或胜者错误")
    if row["scores"] != [n - rank + 10 * kills for rank, kills in zip(ranks, row["kills"])]:
        raise ValueError(f"{code} 原始得分错误")


@dataclass
class _Map:
    # One resampling unit contains all lineups and rotations for a seed.
    games: Counter = field(default_factory=Counter)
    points: Counter = field(default_factory=Counter)
    pair_wins: Counter = field(default_factory=Counter)


def _ratings(players, anchor, pair_wins):
    """Fit the Bradley–Terry model to weighted pairwise finishes, with a draw per observed pair."""
    victories = Counter()
    pairs = []
    for a, b in combinations(sorted(players), 2):
        ab, ba = pair_wins[a, b], pair_wins[b, a]
        if ab + ba:
            pairs.append((a, b, ab + ba + 1))
            victories[a] += ab + 0.5
            victories[b] += ba + 0.5
    strength = dict.fromkeys(players, 1.0)
    for _ in range(5000):
        exposure = dict.fromkeys(players, 0.0)
        for a, b, count in pairs:
            scale = count / (strength[a] + strength[b])
            exposure[a] += scale
            exposure[b] += scale
        updated = {p: victories[p] / exposure[p] for p in players}
        if max(abs(updated[p] / strength[p] - 1) for p in players) < 1e-12:
            return {p: 400 * math.log10(updated[p] / updated[anchor]) for p in players}
        strength = updated
    raise ValueError("BT 实力值未收敛")


def _estimates(blocks, players, anchor, match_count):
    # The historical draw order is the order seeds first occurred in the scored ledger.
    rng = random.Random(0)
    scores = defaultdict(list)
    ratings = defaultdict(list)
    for sample in range(201):
        score = Counter()
        pairs = Counter()
        for n in sorted(blocks):
            maps = list(blocks[n].values())
            draw = rng.choices(maps, k=len(maps)) if sample else maps
            games, points, wins = Counter(), Counter(), Counter()
            for block in draw:
                games.update(block.games)
                points.update(block.points)
                wins.update(block.pair_wins)
            for p in players:
                score[p] += points[p] / games[p] / len(blocks)
            # All sizes receive the same total weight, even though pair counts differ.
            weight = match_count / len(blocks) / sum(wins.values())
            for pair, count in wins.items():
                pairs[pair] += count * weight
        rating = _ratings(players, anchor, pairs)
        for p in players:
            scores[p].append(score[p])
            ratings[p].append(rating[p])
    return scores, ratings


def _interval(values):
    # Exclude the point estimate. The original 200 draws use zero-based indices 5 and 194.
    draws = sorted(values[1:])
    return [draws[5], draws[194]]


def _compare(actual, expected, context):
    for key, value in actual.items():
        ref = expected[key]
        if isinstance(value, list):
            same = len(value) == len(ref) and all(math.isclose(a, b, rel_tol=0, abs_tol=1e-7)
                                                  for a, b in zip(value, ref))
        elif isinstance(value, float):
            same = math.isclose(value, ref, rel_tol=0, abs_tol=1e-7)
        else:
            same = value == ref
        if not same:
            raise ValueError(f"{context} 的 {key} 与正式榜不符")


def _places(values):
    return {p: i for i, p in enumerate(sorted(values, key=values.get, reverse=True), 1)}


def _verify_round(rows, ref, players, sizes, kill_weight, anchor):
    seen, rotations, retries = set(), {}, Counter()
    blocks = defaultdict(dict)
    counts = defaultdict(Counter)
    totals = defaultdict(Counter)
    for row in rows:
        _check_match(row, players, sizes)
        if row["id"] in seen:
            raise ValueError(f"局号重复 {row['id']}")
        seen.add(row["id"])
        if "previous_attempt" in row:
            retries[row["previous_attempt"]] += 1
        seats = row["seats"]
        n = len(seats)
        offset = row["rotation"]
        group = (n, row["map"], row["group"])
        original = (row["seed"], seats[-offset:] + seats[:-offset])
        if not 0 <= offset < n or rotations.setdefault(group, original) != original:
            raise ValueError(f"{row['id']} 换位或种子不一致")
        block = blocks[n].setdefault(row["seed"], _Map())
        finish = [player for _, player in sorted(zip(row["ranks"], seats))]
        block.pair_wins.update(combinations(finish, 2))
        for j, p in enumerate(seats):
            rank, kills = row["ranks"][j], row["kills"][j]
            block.games[p] += 1
            block.points[p] += (100 * (n - rank) + 10 * kill_weight * kills * n) / (n - 1)
            part = dict(games=1, wins=int(rank == 1), kills=kills, rank_sum=rank)
            counts[n, p].update(part)
            totals[p].update(part, raw_total=row["scores"][j], fault_games=int(row["faults"][j] > 0),
                             error_games=int(row["program_errors"][j] > 0))
    if len(seen) != ref["matches"] or sum(g[0] for g in rotations) != len(seen) or set(blocks) != sizes:
        raise ValueError("赛程或换位场次不完整")
    if retries != Counter(ref["previous_attempts"]):
        raise ValueError("补赛记录不符")

    return _check_standings(blocks, counts, totals, ref, players, kill_weight, anchor)


def _check_standings(blocks, counts, totals, ref, players, kill_weight, anchor):
    sizes = sorted(blocks)
    scores, ratings = _estimates(blocks, players, anchor, ref["matches"])
    ranks = _places({p: scores[p][0] for p in players})
    bt_ranks = _places({p: ratings[p][0] for p in players})
    for n in sizes:
        by_size = {}
        for p in players:
            part = counts[n, p]
            mean_rank = part.pop("rank_sum") / part["games"]
            placement = 100 * (n - mean_rank) / (n - 1)
            combat = 10 * kill_weight * n * part["kills"] / (n - 1) / part["games"]
            totals[p]["rank_component"] += placement / len(sizes)
            totals[p]["kill_component"] += combat / len(sizes)
            by_size[p] = placement + combat
            part["mean_rank"] = mean_rank
            part["score"] = by_size[p]
        for p, place in _places(by_size).items():
            counts[n, p]["rank"] = place
    for official in ref["standings"]:
        p = official["player"]
        result = totals[p]
        result.update(rank=ranks[p], score=scores[p][0], mean_rank=result.pop("rank_sum") / result["games"],
                      bt_rating=ratings[p][0], bt_rank=bt_ranks[p])
        _compare(dict(result, score_interval=_interval(scores[p]), bt_interval=_interval(ratings[p])), official, p)
        for n, by_size in official.get("by_size", {}).items():
            _compare(counts[int(n), p], by_size, f"{p} {n} 人局")
    return totals


def verify_game(folder: Path, digest: str, labels: dict[str, str]) -> dict[str, int]:
    reference = json.loads(_checked(folder / "standings.json", digest))
    players = set(reference["players"])
    stages = reference["rounds"]
    if labels.keys() != stages.keys():
        raise ValueError("赛段不完整")
    sizes = {4, 6, 8} if reference["game"] == "knockback" else {4}
    totals = defaultdict(Counter)
    for stage, ref in stages.items():
        raw = _checked(folder / f"{stage}.jsonl.gz", ref["sha256"])
        rows = map(json.loads, gzip.decompress(raw).splitlines())
        results = _verify_round(rows, ref, players, sizes, reference["kill_weight"], reference["bt_anchor"])
        for p, stats in results.items():
            totals[p].update({k: stats[k] for k in ("games", "wins", "kills", "score")})
    if "combined" in reference:
        ranks = _places({p: totals[p]["score"] for p in players})
        for official in reference["combined"]:
            p = official["player"]
            combined = dict(totals[p], rank=ranks[p], score=round(totals[p]["score"] / len(stages), 2))
            _compare(combined, official, p)
    return {label: stages[stage]["matches"] for stage, label in labels.items()}


def verify() -> dict[str, int]:
    return verify_game(DATA, STANDINGS_SHA256, {"r1": "击退擂台第一轮", "r2": "击退擂台第二轮"})
