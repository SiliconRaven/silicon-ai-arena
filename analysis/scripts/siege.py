"""Rebuild or check the schedule report of AI Siege from its public ledger. Runs no match."""
import argparse
from collections import Counter, defaultdict
from fractions import Fraction
import json
from statistics import median

from analysis import HERE
from analysis.stability import Board, rows, sensitivity
from arena import ledger_siege as ledger

REPORT = HERE / "game/siege/RESULTS.md"
MAPS = {"outpost": "前哨", "fork": "岔口", "summits": "群峰"}


class Siege(Board):
    """Attack and defense are the two strata, with equal weight. Both sides of a half share one match."""

    def __init__(self, title, official):
        super().__init__(title, "combined", official, {"attack": (1, 1000), "defense": (1, 1000)})

    def add_half(self, row):
        sides = {row["attacker"]: "attack", row["defender"]: "defense"}
        for key in (None, ("map", row["map"]), *(("opponent", p) for p in sides)):
            self.games[key] += 1
            for player, role in sides.items():
                stat = self.blocks[key][role, player]
                stat[0] += 1
                stat[1] += round(row[role] * 1000)


def table(head, align, body):
    return "\n".join("| " + " | ".join(map(str, r)) + " |" for r in (head, align, *body))


def render():
    reference = json.loads(ledger._checked("standings.json"))
    matches = list(rows(ledger._checked("matches.jsonl.gz")))
    ledger.recalculate(matches, reference)
    names = {p["id"]: p["name"] for p in reference["players"]}
    order = [r["id"] for r in reference["table"]]

    boards = []
    for title, part, field in (("总榜", reference["table"], None),
                               *((MAPS[m], reference["by_map"][m], m) for m in reference["maps"])):
        board = Siege(title, {r["id"]: r["score"] for r in part})
        for row in matches:
            if field in (None, row["map"]):
                board.add_half(row)
        full = board.check()
        records = []
        maps = sensitivity(board, full, "map", records)[0] if field is None else "—"
        opponents, flips, _ = sensitivity(board, full, "opponent", records)
        boards.append((title, board, full, maps, opponents, flips, records))
    if any(b[5] for b in boards) or any(r["first"] != "astra" for r in boards[0][6]):
        raise ValueError("出现换冠，请核对报告正文")
    overall = boards[0][6]
    stability = table(("榜单", "局数", "第一名", "去地图", "去对手"), ("---", "---:", "---", "---", "---"),
                      [(t, b.games[None], names[next(iter(full))], maps, opponents)
                       for t, b, full, maps, opponents, _, _ in boards])
    moved = table(("去掉", "剩下局数", "第一名", "第二名", "换位人数", "最大名次变动"),
                  ("---", "---:", "---", "---", "---:", "---:"),
                  [(MAPS.get(r["excluded"]) or names[r["excluded"]], len(matches) - r["removed_games"],
                    f"{names[r['first']]} {r['first_score']:.2f}", f"{names[r['second']]} {r['second_score']:.2f}",
                    r["moved_count"], r["max_shift"]) for r in overall])

    # Both halves of a pair on one map: did this player breach, and did its own core stand?
    pairs = defaultdict(dict)
    for row in matches:
        breached = row["reason"] == "breach"
        group = row["id"].rsplit("-", 1)[0]
        pairs[row["attacker"], group]["breach"] = breached
        pairs[row["defender"], group]["hold"] = not breached
    outcomes = defaultdict(Counter)
    for (player, _), result in pairs.items():
        outcomes[player][result["breach"], result["hold"]] += 1
    both = table(("选手", "打穿且守住", "只打穿", "只守住", "都没做到"), ("---", *["---:"] * 4),
                 [(names[p], *(outcomes[p][k] for k in ((True, True), (True, False), (False, True), (False, False))))
                  for p in order])

    pace = []
    for p in order:
        won = [r for r in matches if r["attacker"] == p and r["reason"] == "breach"]
        lost = [r for r in matches if r["defender"] == p and r["reason"] == "breach"]
        pace.append((names[p], len(won), f"{median(r['tick'] for r in won) / 30:.1f}",
                     f"{sum(r['attack_spent'] for r in won) / len(won):,.0f}", len(lost),
                     f"{median(r['tick'] for r in lost) / 30:.1f}"))
    pace = table(("选手", "打穿局数", "打穿用时中位数（秒）", "打穿时平均花费", "被打穿局数", "被打穿用时中位数（秒）"),
                 ("---", *["---:"] * 5), pace)

    # Score the board as if nothing had ever been replayed.
    repeated = [r for r in matches if r["earlier"]]
    first = [dict(r, attack=r["earlier"][0]["attack"], defense=round(100 - r["earlier"][0]["attack"], 3))
             if r["earlier"] else r for r in matches]
    scores = {p: tuple(Fraction(sum(round(r[role] * 1000) for r in first if r[side] == p), 1000 * 27)
                       for side, role in (("attacker", "attack"), ("defender", "defense"))) for p in order}
    alternative = {p: round(sum(s) / 2, 2) for p, s in scores.items()}
    if sorted(order, key=lambda p: -alternative[p]) != order:
        raise ValueError("采用第一次的比分后名次有变，请核对报告正文")
    changed = sum(any(e["attack"] != r["attack"] for e in r["earlier"]) for r in repeated)
    official = {r["id"]: r["score"] for r in reference["table"]}
    replays = table(("选手", "正式总分", "都用第一次的比分", "相差"), ("---", *["---:"] * 3),
                    [(names[p], f"{official[p]:.2f}", f"{float(alternative[p]):.2f}",
                      f"{float(alternative[p]) - official[p]:+.2f}") for p in order])

    return f"""# 基地攻防 · 赛程与成绩

[分析首页](../../README.md) · [正式比分](../../../results/siege.md) · [逐局记录](../../../results/ledgers/siege/matches.jsonl.gz) · [游戏和选手交卷](../../../games/ai-siege/README.md)

[地图与对手敏感性](#地图与对手敏感性) · [换边成绩](#换边成绩) · [打穿的快慢](#打穿的快慢) · [重打的影响](#重打的影响) · [复核方法](#复核方法)

基地攻防只有这一页。练习和改版、逐回合故障要从编程对话和回放里整理，还没有做。

## 地图与对手敏感性

去掉任何一张图，或者去掉任何一位对手，第一名都没变。

每格依次为 **换冠次数/可计算次数 · 至少一人换位的次数 · 单人最大名次变动**。去对手时不去掉第一名自己。局数不能跨行相加。

{stability}

总榜逐次剔除的结果：

{moved}

## 换边成绩

每对选手在每张图上打两局，换边，各攻一次、守一次。每位选手有 27 组。

{both}

## 打穿的快慢

一局最长 90 秒，双方各有 8,100 元。打穿得越早、花得越少，进攻分越高。

{pace}

被打穿局数少的选手，用时中位数只代表那几局，不宜拿来比较。

## 重打的影响

{len(repeated)} 局因为有兵或炮塔没赶上回答而重打，其中 {changed} 局的几次比分不同，正式成绩取最后一次。如果每局都取第一次的比分，十个人的名次不变。

{replays}

`p094-0`（岔口图，豆包攻 Sol）没有重打，按正式成绩计。这一局赛事方的 `unit_host` 中途退出，经过见[成绩页](../../../results/siege.md)。

## 复核方法

所有数字都从公开逐局账本重算。先核对赛程、每局比分和总榜，再整局删除并重算。总分是进攻均分和防守均分的平均，去掉一局会同时影响攻守双方。

在仓库根目录执行 `python -m analysis.siege` 只读核对本页，追加 `--write` 重建。完整账本校验另见 `python -m arena.verify_results siege`。

每对选手在每张图上只有一组两局，选手程序和方案都是固定的。这些结果描述这一届的赛程，不能当作独立试验或未来胜率。
"""


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write", action="store_true", help="从逐局账本重建本页")
    args = parser.parse_args(argv)
    body = render().encode("utf-8")
    if args.write:
        REPORT.parent.mkdir(parents=True, exist_ok=True)
        REPORT.write_bytes(body)
    elif not REPORT.is_file() or REPORT.read_bytes() != body:
        parser.exit(1, "game/siege/RESULTS.md 与账本复算结果不一致。\n")
    print("game/siege/RESULTS.md OK")


if __name__ == "__main__":
    main()
