"""Offline leave-one-block-out checks for the published points tables."""
from collections import defaultdict
import gzip
import json
import math

from arena import ledger_chain as chain, ledger_dungeon as dungeon, ledger_element as element
from arena import ledger_escort as escort, ledger_knockback as knockback, ledger_mech as mech
from arena import ledger_smash as smash


def rows(raw):
    return map(json.loads, gzip.decompress(raw).splitlines())


def reference(module):
    return json.loads((module.DATA / "standings.json").read_bytes())


class Board:
    """Subtract whole matches, retaining all score strata and their original weights."""

    def __init__(self, title, mode, official, tiers, groups=None):
        self.title, self.mode, self.official = title, mode, official
        self.tiers = tiers  # tier -> (weight, point divisor)
        self.groups = groups or {p: p for p in official}
        self.blocks = defaultdict(lambda: defaultdict(lambda: [0, 0, 0, 0]))
        self.games = defaultdict(int)

    def add(self, field, tier, entries):
        # Per player: summed point numerator, first tie-break, second tie-break.
        keys = [None, ("map", field)]
        keys.extend(("opponent", g) for g in {self.groups[p] for p in entries})
        for key in keys:
            self.games[key] += 1
            block = self.blocks[key]
            for p, (points, first, second) in entries.items():
                stat = block[tier, p]
                stat[0] += 1
                stat[1] += points
                stat[2] += first
                stat[3] += second

    def rank(self, removed=None):
        result = {}
        for p in self.official:
            if removed == ("opponent", self.groups[p]):
                continue
            score = first = second = weight = 0
            for tier, (w, divisor) in self.tiers.items():
                total = self.blocks[None][tier, p]
                cut = self.blocks.get(removed, {}).get((tier, p), (0,) * 4) if removed else (0,) * 4
                games, points, a, b = (x - y for x, y in zip(total, cut))
                if not games:
                    return None
                value = points / divisor / games
                if self.mode == "escort":
                    value = points
                if self.mode.startswith("mech"):
                    value = round(points / (divisor * games), 6)
                score += w * value
                weight += w
                first += a
                second += b
            score /= weight
            if self.mode in ("chain", "element", "mech-total"):
                score = round(score, {"chain": 4, "element": 2, "mech-total": 6}[self.mode])
            if self.mode == "mech":
                first = round(first, 4)
            result[p] = score, first, second
        return dict(sorted(result.items(), key=lambda p: (-p[1][0], -p[1][1], -p[1][2], p[0])))

    def check(self):
        full = self.rank()
        if full is None or list(full) != list(self.official):
            raise ValueError(f"{self.title} 名次不符 {full}")
        for p, expected in self.official.items():
            value = full[p][0]
            if self.mode in ("dungeon", "combined"):
                value = round(value, 2)
            if not math.isclose(value, expected, abs_tol=1e-7, rel_tol=0):
                raise ValueError(f"{self.title} {p} 得分不符 {value} vs {expected}")
        return full


def chain_boards():
    index = json.loads((chain.DATA / "index.json").read_bytes())
    for stage, label in chain.STAGES.items():
        ref, raw = chain._load(stage, index)
        names = {r["team_idx"]: r["name"] for r in ref["table"]}
        board = Board("链球" + label, "chain", {r["name"]: r["avg_score"] for r in ref["table"]},
                      {4: (1, 10000)})
        for r in rows(raw):
            board.add(r["map"], 4, {names[p]: (round(r["scores"][i] * 10000), i == r["winner"], 0)
                                    for i, p in enumerate(r["seats"])})
        yield board


def element_boards():
    ref = reference(element)
    names = {p["id"]: p["name"] for p in ref["players"]}
    for stage in ("r1", "r2"):
        official = {names[r["id"]]: r["score"] for r in ref["stages"][stage]["table"]}
        board = Board(element.STAGES[stage][0], "element", official, {n: (1, 10000) for n in element.SIZES})
        for r in rows(element._checked(stage + ".jsonl.gz")):
            board.add(r["map"], len(r["seats"]), {
                ref["players"][p]["name"]: (round(r["scores"][i] * 10000), i == r["winner_seat"], 0)
                for i, p in enumerate(r["seats"])})
        yield board


def points(table):
    return {r["player"]: r["score"] for r in sorted(table, key=lambda x: x["rank"])}


def dungeon_boards():
    ref = reference(dungeon)
    tiers = {n: (1, n - 1) for n in dungeon.SCHEDULE}
    overall = Board("机器人综合", "dungeon", points(ref["table"]), tiers)
    parts = {n: Board(f"机器人 {n} 人", "dungeon", points(ref["by_size"][str(n)]), {n: tiers[n]})
             for n in tiers}
    for r in rows(dungeon._checked("matches.jsonl.gz")):
        n = len(r["seats"])
        entries = {p: (100 * (n - rank) + n * k, 0, 0)
                   for p, rank, k in zip(r["seats"], r["ranks"], r["kill_points"])}
        for board in (overall, parts[n]):
            board.add(f"{n}p-{r['map']:03}", n, entries)
    yield overall
    yield from parts.values()


def brawl_boards(module, title, sizes):
    ref = reference(module)
    tiers = {(stage, n): (1, n - 1) for stage in ref["rounds"] for n in sizes}
    combined = Board(title + "综合", "combined", points(ref["combined"]), tiers) if "combined" in ref else None
    for stage, target in ref["rounds"].items():
        board = Board(title + " " + stage, "brawl", points(target["standings"]),
                      {k: v for k, v in tiers.items() if k[0] == stage})
        for r in rows((module.DATA / f"{stage}.jsonl.gz").read_bytes()):
            n = len(r["seats"])
            entries = {p: (100 * (n - rank) + 10 * ref["kill_weight"] * n * k, 0, 0)
                       for p, rank, k in zip(r["seats"], r["ranks"], r["kills"])}
            field = f"{stage}-{n}p-{r['map']:03}"
            board.add(field, (stage, n), entries)
            if combined:
                combined.add(field, (stage, n), entries)
        yield board
    if combined:
        yield combined


def escort_board():
    ref = reference(escort)
    board = Board("推车", "escort", {r["team"]: r["points"] for r in ref["table"]}, {3: (1, 1)})
    for r in rows(escort._checked("matches.jsonl.gz")):
        board.add(r["map"], 3, {p: (t["points"], t["rank"] == 1, t["rank"] == 2)
                                for p, t in r["teams"].items()})
    return board


def members(seats):
    return sorted({s.rsplit("-", 1)[0] for s in seats})


def mech_boards():
    ref = reference(mech)
    groups = {p: "+".join(members(t["seats"])) for t in ref["stages"]["team1"]["table"]
              for p in members(t["seats"])}
    overall = Board("机甲个人综合", "mech-total", {r["player"]: r["weighted_rate"] for r in ref["overall"]},
                    {s: (w, 10) for s, _, _, _, w in mech.STAGES}, groups)
    for stage, name, _, _, _ in mech.STAGES:
        official = {"+".join(members(t["seats"])): t["rate"] for t in ref["stages"][stage]["table"]}
        board = Board(name, "mech", official, {stage: (1, 10)})
        for r in rows(mech._checked(stage + ".jsonl.gz")):
            teams, players = {}, {}
            for side in range(2):
                pair = members(r["seats"][2 * side:2 * side + 2])
                team = "+".join(pair)
                hp = r["team_hp"]
                value = r["points"][side]
                teams[team] = value, hp[side] - hp[1 - side], 0
                for p in pair:
                    if stage != "solo" and groups[p] != team:
                        raise ValueError("搭档发生变化")
                    players[p] = value, 0, 0
            board.add(r["map"], stage, teams)
            overall.add(r["map"], stage, players)
        yield board
    yield overall


def boards():
    for game, items in (
        ("chain", chain_boards()),
        ("element", element_boards()),
        ("dungeon", dungeon_boards()),
        ("knockback", brawl_boards(knockback, "击退", (4, 6, 8))),
        ("smash", brawl_boards(smash, "全明星", (4,))),
        ("escort", (escort_board(),)),
        ("mech", mech_boards()),
    ):
        for board in items:
            yield game, board


def sensitivity(board, baseline, dimension, records=None):
    """Compare with the published order restricted to the surviving participants."""
    cases = changes = flips = jump = 0
    examples = []
    margins = []
    for key in sorted(k for k in board.blocks if k and k[0] == dimension):
        if key == ("opponent", board.groups[next(iter(baseline))]):
            continue
        ranking = board.rank(key)
        if ranking is None:
            continue
        if board.mode not in ("chain", "element") and len(set(ranking.values())) != len(ranking):
            raise ValueError(f"{board.title} {key} 出现未处理的并列")
        original = [p for p in baseline if p in ranking]
        cases += 1
        changes += original != list(ranking)
        shifts = [abs(i - original.index(p)) for i, p in enumerate(ranking)]
        jump = max(jump, *shifts)
        winner, runner = list(ranking)[:2]
        if records is not None:
            records.append({
                "record_type": "exclusion",
                "board": board.title,
                "dimension": dimension,
                "excluded": key[1],
                "removed_games": board.games[key],
                "first": winner,
                "first_score": round(ranking[winner][0], 10),
                "second": runner,
                "second_score": round(ranking[runner][0], 10),
                "moved_count": sum(d > 0 for d in shifts),
                "max_shift": max(shifts),
            })
        margins.append((ranking[winner][0] - ranking[runner][0], key[1]))
        if winner != original[0]:
            flips += 1
            leader = original[0]
            examples.append(
                f"- {board.title}去掉 {key[1]} 参与的 {board.games[key]:,} 局，剩下 "
                f"{board.games[None] - board.games[key]:,} 局。{leader} 从 {baseline[leader][0]:.6g} "
                f"变为 {ranking[leader][0]:.6g}，降到第 {list(ranking).index(leader) + 1}。"
                f"{winner} 从 {baseline[winner][0]:.6g} 变为 {ranking[winner][0]:.6g}，升至第一。")
    return (f"{flips}/{cases} · {changes} · {jump}" if cases else "不可估"), examples, margins


def sections():
    tables, examples = defaultdict(list), defaultdict(list)
    records = defaultdict(list)
    for game, board in boards():
        full = board.check()
        maps, map_flips, margins = sensitivity(board, full, "map", records[game])
        opponents, flips, _ = sensitivity(board, full, "opponent", records[game])
        if map_flips:
            raise ValueError("出现去地图换冠，请核对报告正文")
        examples[game].extend(flips)
        tables[game].append(f"| {board.title} | {board.games[None]:,} | {next(iter(full))} | {maps} | {opponents} |")
        if board.title == "链球第一期上半场":
            for _, field in margins:
                if list(board.rank(("map", field)))[:2] != list(full)[:2]:
                    raise ValueError("链球上半场前二发生变化")
            moved = list(board.rank(("map", "meadow_village"))).index("Muse Ember 1.1") + 1
            lo, hi = min(margins), max(margins)
            first, second = list(full)[:2]
            gap = (full[first][0] - full[second][0]) * 100
            spread = (f"链球第一期上半场，GPT-6.2 Astra 和 GPT-6.2 Sol 在完整榜的网页场均相差 {gap:.2f} 分。"
                      f"分别去掉八张图中的一张，前两名顺序保持不变，分差最小 **{lo[0]*100:.2f}**"
                      f"（去掉 {lo[1]}），最大 **{hi[0]*100:.2f}**（去掉 {hi[1]}）。"
                      f"中游更敏感。去掉草原小村（meadow_village）后，Muse Ember 1.1 从第 9 降到第 {moved}。")
    if sum(map(len, tables.values())) != 24 or sum(map(len, examples.values())) != 2:
        raise ValueError("榜单数量或换冠情况变动，请核对报告正文")

    notes = {
        "chain": spread,
        "dungeon": "机器人四人档一次删掉 40% 的对局。某个对手出现时，另外三人的组合也随之确定了一部分。"
                   "删掉这些局会同时改变剩余选手的对手构成、地图分布和出场次数。"
                   "不能据此认定 qwen 专门克制某人，也不能把四人档的变化外推到综合榜。",
    }
    reports = {}
    for game, table in tables.items():
        lines = ["逐一去掉一个地图单元，第一名都没变。"]
        lines.extend(examples[game])
        if game in notes:
            lines += ["", notes[game]]
        lines += [
            "",
            "每格依次为 **换冠次数/可计算次数 · 至少一人换位的次数 · 单人最大名次变动**。"
            "例如 0/8 · 3 · 2 表示八次都保住榜首，其中三次有人换位，最大移动两名。"
            "局数是本榜原始局数，不能跨行相加。",
            "",
            "| 榜单 | 局数 | 原第一名 | 去地图 | 去对手 |",
            "|---|---:|---|---|---|",
            *table, "",
            method(game),
        ]
        reports[game] = "\n".join(lines)
    return reports, dict(records)


def method(game):
    specific = {
        "chain": "原始场均取四位小数排序，网页分再乘 100。番外十二人榜复用十人榜部分对局。",
        "element": "逐局分取四位小数，2、4、8 人档场均等权后保留两位。Helium 补测没有正式排名。",
        "escort": "按总积分、第一和第二名次数排序。三队永远同场，无法估计去对手结果。",
        "mech": "团体赛按队、单人赛按人，个人综合榜按两轮固定搭档成对删除，连同单人赛涉及其中任一人的局一起去掉。"
                "分榜按六位得分率、四位净血量排序，个人综合按两轮团体与单人赛 1∶1∶2 加权后取六位。",
        "dungeon": "使用击杀积分。十人档所有人同场，所以该档和五档综合榜无法估计去对手结果。",
        "knockback": "每击杀系数为 10，再乘人数除以人数减一。综合榜再按两轮等权。只看积分榜，不分析 BT 实力值。",
        "smash": "每击杀系数为 20，再乘人数除以人数减一。只看积分榜，不分析 BT 实力值。",
    }
    detail = specific[game]
    if game in ("chain", "element"):
        detail += "同分按胜场再按名称，累计逐局四位分时用整数避免相减误差。"
    if game in ("dungeon", "knockback", "smash"):
        detail = "按轮次、人数档、图号删除该单元全部组和换位局。用名次与击杀项的未舍入分按人数档等权。" + detail
    else:
        detail = "按地图名跨档删除。" + detail
    return f"""- 从公开逐局账本读取最终计分局。先逐榜核对所有人的主分和顺序，再整局删除并重算，保留其余局的原始名次、击杀、得分及赛档权重。缺少任何必需分档就跳过该次。
- 去对手时，只统计原冠军仍参赛的情形，删掉原冠军本人、其队或固定搭档的情形全部排除。三项指标用同一分母。原榜先划掉被删者并顺次递补，再比较两份剩余名单。按各人或队剩余出场的赛果重新计分。
- {detail}实际重排中没有需要另定规则的并列。
- 综合榜与分榜可能共享数据。每次剔除后留下的赛程大量重叠。这些次数只描述固定交卷和已选赛程的敏感性，不能当独立试验、未来胜率或模型能力的因果证据。未参赛程序、新地图、重新运行时的随机波动均未覆盖。去掉 1/430 个单元与去掉 1/6 种地图的影响范围差别很大，不能按换位比例评比游戏。"""


if __name__ == "__main__":
    from analysis.outcomes import main
    main()
