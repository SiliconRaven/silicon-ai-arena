"""Audit repeated finishing positions in complete public seat rotations."""
import argparse
from collections import Counter, defaultdict
from itertools import permutations
import json
from pathlib import Path

from analysis.stability import chain, dungeon, element, escort, knockback, mech, smash, members, rows

REPORT = Path(__file__).with_name("ROTATION.md")


def chain_ends(row):
    """Infer unique endpoints only when the official placement split is unambiguous."""
    order = row["ranks"]
    points = tuple(round(row["scores"][i] * 6) for i in order)
    kills = row.get("kills", round((sum(row["scores"]) - 2) * 2))
    bounds = chain._kill_bounds(points, kills)
    if any(low != high for low, high in bounds):
        return None
    first = order[0] if points[0] - 3 * bounds[0][0] == 6 else None
    last = order[-1] if points[-1] - 3 * bounds[-1][0] == 0 else None
    return first, last


def strict_ends(ranks):
    return tuple(ranks.index(x) if ranks.count(x) == 1 else None
                 for x in (min(ranks), max(ranks)))


class GroupTable:
    def __init__(self, title, mode="cycle"):
        self.title = title
        self.mode = mode
        self.groups = defaultdict(list)

    def add(self, row, seats, ends):
        seats = tuple(seats)
        if len(set(seats)) != len(seats):
            raise ValueError(f"{self.title} 阵容中存在重复席位")
        key = (row["map"], row.get("round"), row.get("group"),
               None if self.mode == "escort" else row["seed"], tuple(sorted(seats)))
        self.groups[key].append((seats, row.get("lanes"), ends))

    def complete(self, games):
        seats = games[0][0]
        if self.mode == "mech":
            target = {(pair, lane) for pair in permutations(seats) for lane in ("parallel", "crossed")}
        elif self.mode == "escort":
            target = {(order, None) for order in permutations(seats)}
        else:
            target = {(seats[i:] + seats[:i], None) for i in range(len(seats))}
        return len(games) == len(target) and {(order, lane) for order, lane, _ in games} == target

    def tally(self):
        counts = defaultdict(Counter)
        totals = Counter()
        for games in self.groups.values():
            players = games[0][0]
            for p in players:
                counts[p]["scheduled"] += 1
            if not self.complete(games):
                totals["incomplete"] += 1
                continue
            if any(ends is None for _, _, ends in games):
                totals["ambiguous"] += 1
                continue
            totals["eligible"] += 1
            hits = [Counter(), Counter()]
            draws = 0
            for seats, _, ends in games:
                for i, index in enumerate(ends):
                    if index is not None:
                        hits[i][seats[index]] += 1
                if None in ends:
                    totals["ties"] += 1
                    draws += 1
            for p in players:
                c = counts[p]
                c["groups"] += 1
                c["first"] += hits[0][p] == len(games)
                c["last"] += hits[1][p] == len(games)
                c["both"] += bool(hits[0][p] and hits[1][p])
                c["draw"] += draws > 0
                c["draws"] += draws == len(games)
        return totals, counts

    def section(self):
        totals, counts = self.tally()
        team = self.mode == "mech"
        who = "战队" if self.mode == "escort" else "参赛方"
        width = {"mech": 4, "escort": 6}.get(self.mode, len(next(iter(self.groups.values()))[0][0]))
        intro = (f"每组 {width} 局，纳入 {totals['eligible']:,} / {len(self.groups):,} 组。"
                 f"换位不完整 {totals['incomplete']} 组，名次分拆解不确定 {totals['ambiguous']} 组。")
        if totals["ties"]:
            intro += f"纳入组中有 {totals['ties']:,} 局" + ("平局。" if team else "首位或末位并列。")
        header = "全负 | 全胜 | 有胜有负 | 含平局 | 全平" if team else "全组末位 | 全组第一 | 首末均有"
        lines = [f"## {self.title}", "", intro, "", f"| {who} | 纳入组 / 出场组 | {header} |",
                 "|---|" + "---:|" * (6 if team else 4)]
        for p, c in sorted(counts.items(), key=lambda t: (-t[1]["last"], t[0])):
            values = [c[k] for k in ("last", "first", "both")]
            if team:
                values.extend((c["draw"], c["draws"]))
            lines.append(f"| {p} | {c['groups']:,} / {c['scheduled']:,} | "
                         + " | ".join(f"{x:,}" for x in values) + " |")
        return lines + [""]


def boards():
    index = json.loads((chain.DATA / "index.json").read_bytes())
    for stage, name in chain.STAGES.items():
        ref, raw = chain._load(stage, index)
        names = {p["team_idx"]: p["name"] for p in ref["table"]}
        table = GroupTable("链球" + name)
        for r in rows(raw):
            table.add(r, [names[p] for p in r["seats"]], chain_ends(r))
        yield table

    players = json.loads(element._checked("standings.json"))["players"]
    for module, stages in (
        (element, {k: v[0] for k, v in element.STAGES.items()}),
        (dungeon, {"matches": "机器人"}),
        (knockback, {"r1": "击退第一轮", "r2": "击退第二轮"}),
        (smash, {"r2": "全明星第二轮"}),
    ):
        for stage, title in stages.items():
            filename = stage + ".jsonl.gz"
            if module in (knockback, smash):
                ref = json.loads(knockback._checked(module.DATA / "standings.json", module.STANDINGS_SHA256))
                raw = knockback._checked(module.DATA / filename, ref["rounds"][stage]["sha256"])
            else:
                raw = module._checked(filename)
            tables = {}
            missing_seeds = 0
            for r in rows(raw):
                missing_seeds += r["seed"] is None
                seats = r["seats"]
                if module is element:
                    seats = [players[p]["name"] for p in seats]
                size = len(seats)
                if size not in tables:
                    tables[size] = GroupTable(f"{title} · {size} 人")
                tables[size].add(r, seats, strict_ends(r.get("places") or r["ranks"]))
            if missing_seeds != (4990 if module is dungeon else 0):
                raise ValueError(f"{title} 种子覆盖率变化，请核对分组说明")
            yield from (tables[n] for n in sorted(tables))

    for stage, name, *_ in mech.STAGES:
        table = GroupTable(name, "mech")
        for r in rows(mech._checked(stage + ".jsonl.gz")):
            seats = ["+".join(members(r["seats"][i:i+2])) for i in (0, 2)]
            winner = r["winner"]
            table.add(r, seats, (winner, 1 - winner) if winner is not None else (None, None))
        yield table

    table = GroupTable("推车护送 · 跨种子对照", "escort")
    seeds = set()
    for r in rows(escort._checked("matches.jsonl.gz")):
        teams = r["teams"]
        seats = sorted(teams, key=lambda p: teams[p]["spawn"])
        key = r["round"], r["map"], r["seed"]
        if key in seeds or [teams[p]["spawn"] for p in seats] != [0, 1, 2]:
            raise ValueError("推车种子或出生位分布发生变化")
        seeds.add(key)
        table.add(r, seats, strict_ends([teams[p]["rank"] for p in seats]))
    yield table


def render():
    lines = [
        "# 换位后仍然垫底，还是也能拿第一？",
        "",
        "按[逐局账本](../results/README.md)中的赛段、人数、图号和出场阵容分组，"
        "有赛程组号时也固定组号。除机器人小队缺种子和推车跨种子两种情况外，同组各局的种子相同。"
        "全组末位表示每一局都单独垫底，首末均有表示至少一次独占第一、一次独占末位。"
        "这些现象可以定位值得复盘的对局，不能证明换位导致输赢，也不能判定程序故障。",
        "",
        "[链球](#链球第一期上半场) · [元素](#元素第一轮--2-人) · [机器人小队](#机器人--2-人) · "
        "[击退](#击退第一轮--4-人) · [全明星](#全明星第二轮--4-人) · "
        "[机甲](#机甲团体赛第一轮) · [推车](#推车护送--跨种子对照)",
        "",
        "## 怎样读表",
        "",
        "- 每项数字按组计数，分母为该选手或队伍的纳入组数。出场组包括被排除的组。"
        "单人混战要求全部循环移位各出现一次。两人局只要两场中各胜一次就会计入首末均有。"
        "人数不同，达到全组末位的难度也不同。各档单列，链球番外的复用场次不跨榜相加。",
        "- 链球的 ranks 按完赛顺序列出席号。依照[官方复算](../arena/ledger_chain.py)，"
        "从总分中分离击杀奖励和并列均分。第一期下半场没有全场击杀字段，用四席合计分反推。"
        "名次分有多解时剔除整组。并列首位或末位时，该局对应一端无人独占，另一端仍可计入。"
        "其他混战按账本逐席名次计算，未重新判定游戏内平局。",
        "- 机器人小队 5,000 局中，只有两人档 0 号图的 10 局留存种子。其余 4,990 局按图号和赛程分组，"
        "无法另行核对各局随机种子。",
        "- 机甲固定两边阵容，左右互换并各打平行、交叉两种线路。单人双机作为一方。"
        "有胜有负可包含平局，全平也计入含平局。使用账本最终采纳的赛果。",
        "- 推车按队统计。360 局中同轮同图同种子各仅一局，**同种子完整组为零**，"
        "无法计算同条件换位指标。末表单列同轮同图的全部六种出生位排列，种子随局变化。",
        "",
        "运行 `python -m analysis.rotation` 可只读复核本文。加 `--write` 可重建。",
        "",
    ]
    for table in boards():
        if table.title == "元素第二轮 · 4 人":
            _, totals = table.tally()
            a, b = totals["豆包 Seed Evolving"], totals["MiniMax M4"]
            lines[2:2] = [
                f"元素第二轮四人局中，豆包在 {a['groups']:,} 组里有 {a['last']} 组四次都垫底，"
                f"另有 {a['both']} 组既拿过第一又垫过底。MiniMax M4 在 {b['groups']:,} 组中，"
                f"这两项分别为 {b['last']} 和 {b['both']} 组。"
                "该轮[回放未记录程序故障](ELEMENT_FAULTS.md)。", "",
            ]
        lines.extend(table.section())
    return "\n".join(lines)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write", action="store_true", help="重建 Markdown")
    args = parser.parse_args(argv)
    report = render()
    if args.write:
        REPORT.write_text(report, encoding="utf-8", newline="\n")
    elif report != REPORT.read_text(encoding="utf-8"):
        parser.exit(1, "换位报告与账本不一致。\n")
    print("换位报告已按公开账本复算。")


if __name__ == "__main__":
    main()
