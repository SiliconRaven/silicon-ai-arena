"""Check replay aggregates against public ledgers without opening private archives."""
import argparse
from collections import Counter, defaultdict
from pathlib import Path

from analysis.faults import LEDGERS, read, rows

DATA = Path(__file__).with_suffix(".json")
REPORT = DATA.with_name("REPLAY_FAULTS.md")
STAGES = {
    "mech/team1": ("机甲团体 R1", 1344), "mech/team2": ("机甲团体 R2", 1344),
    "mech/solo": ("机甲单人双机", 5760), "knockback/r1": ("击退 R1", 3000),
    "knockback/r2": ("击退 R2", 3000), "smash/r2": ("全明星 R2", 2640),
}
GAME_KEYS = {"hit", "f_games", "e_games", "retry_hit", "turns", "multi_turns"}
SEAT_KEYS = {"n", "hit", "f_hit", "e_hit", "f", "share", "validation", "multi_f", "multi_e"}


def require(ok, label):
    if not ok:
        raise ValueError(f"回放汇总与账本或计数约束不符 {label}")


def counts(obj, fields, label):
    require(set(obj) == fields and all(type(n) is int and n >= 0 for n in obj.values()), label)


def check(stage, data):
    games = STAGES[stage][1]
    mech = stage.startswith("mech/")
    counts({k: v for k, v in data.items() if k != "players"}, GAME_KEYS, stage)
    people = data["players"]
    ledger = defaultdict(Counter)
    expected = Counter()
    seen = set()
    retries = width = 0
    for row in rows(LEDGERS / (stage + ".jsonl.gz")):
        seen.add(row["id"])
        width = max(width, len(row["seats"]))
        retry = bool(row.get("rerun") or "previous_attempt" in row)
        retries += retry
        for j, p in enumerate(row["seats"]):
            c = ledger[p]
            c["n"] += 1
            if not mech:
                f, e = row["faults"][j], row["program_errors"][j]
                c.update(f=f, e=e, f_hit=int(bool(f)), e_hit=int(bool(e)), hit=int(bool(f or e)))
        if not mech:
            f, e = any(row["faults"]), any(row["program_errors"])
            expected.update(f_games=int(f), e_games=int(e), hit=int(f or e), retry_hit=int(retry and (f or e)))
    require(len(seen) == games and people.keys() == ledger.keys(), stage)
    require(all(data[k] == n for k, n in expected.items()), stage)
    total = Counter()
    for p, c in people.items():
        counts(c, SEAT_KEYS, p)
        e = c["share"] + c["validation"]
        require(all(dict(c, e=e)[k] == n for k, n in ledger[p].items()), p)
        require(c["multi_f"] <= c["f"] and c["multi_e"] <= e, p)
        require(max(c["f_hit"], c["e_hit"]) <= c["hit"] <= min(c["n"], c["f_hit"] + c["e_hit"]), p)
        for hits, events in [(c["f_hit"], c["f"]), (c["e_hit"], e)]:
            require(hits <= events and bool(hits) == bool(events), p)
        total.update(c)
    for field, seat in [("hit", "hit"), ("f_games", "f_hit"), ("e_games", "e_hit")]:
        require(data[field] <= total[seat] <= width * data[field] and data[field] <= games, stage)
    hit = data["hit"]
    require(max(data["f_games"], data["e_games"]) <= hit <= data["f_games"] + data["e_games"], stage)
    require(data["retry_hit"] <= min(retries, hit) and hit - data["retry_hit"] <= games - retries, stage)
    multi = total["multi_f"] + total["multi_e"]
    turns = data["multi_turns"]
    require(2 * turns <= multi <= width * turns, stage)
    require(hit <= data["turns"] == total["f"] + total["share"] + total["validation"] - multi + turns, stage)
    return total, retries


def render(data):
    require(data.keys() == STAGES.keys(), "赛段")
    lines = ["""# 三款游戏的正式回放异常

击退两轮中，Kimi 的故障从 47 次升至 57 次。拆开看，只有它一席出现异常的故障两轮都是 40 次，有其他席同回合异常的从 7 次增至 17 次。同期内部超时从 20 次降到 6 次，其中校验阶段从 2 次降到 0 次。两轮各出场 1,668 席。仅看故障总数，会漏掉这两种变化。

## 怎样读表

- F 是结算 faults，本批逐条对应 timeout。E 是 program_errors，逐条对应内部份额超时。表中按原文 over its time share 和带 during validation 后缀的两类分列为「份额」与「校验」。E 记录的 share_ms 在击退为 80，在机甲和全明星为 60。F 没有同样的耗时证据。
- 按赛段、局、回合、座位去重，729 条记录没有重复键，异常记录的 orders 均为空。一次异常不等于输掉一局。受影响席按同局同座只计一次，受影响局也只计一次。机甲单人赛的两个程序各算一席。
- 「多席」指同局同回合至少两席有任一异常，允许 F、E 混合。多席 F/E 列分别计其中两类事件，已包含在总数中。多席回合按局号和回合号去重。重赛栏分母只含带重赛或前次尝试标志的最终计分局，分子只看这些局最终的异常。

| 赛段 | F 次 | 份额次 | 校验次 | F 局 | E 局 | 异常局 / 总局 | 异常席 / 出场席 | 多席回合 / 异常回合 | 重赛中异常局 / 重赛局 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|"""]
    for stage, (name, games) in STAGES.items():
        a = data[stage]
        c, retries = check(stage, a)
        retry = f"{a['retry_hit']}/{retries}" if retries else "—"
        lines.append(f"| {name} | {c['f']} | {c['share']} | {c['validation']} | {a['f_games']} | {a['e_games']} | "
                     f"{a['hit']}/{games} | {c['hit']}/{c['n']} | {a['multi_turns']}/{a['turns']} | {retry} |")
    lines.append("""
机甲团体 R1 有十份程序全程未记异常。R2 有 123/167 次 E 落在多席回合，单人双机为 180/213 次，全明星为 62/81 次。多席同时超时值得检查调度和共用资源，也可能来自当回合共同面对的复杂局面。回放无法区分这些原因。单席异常也不能排除调度影响。

击退 R2 的 152 个补赛局最终均无异常。机甲三段共有 29 个重赛局最终出现异常，前一次为何作废不能靠最终结果推断。Kimi 在候选之间查时，单次模拟仍可能跨越预算，详见[代码与计时证据](FAILURES.md)。这些记录无法定位具体耗时函数。

## 分席明细

标识沿用账本。F 席、E 席可重叠。零只表示计分回放未记这两类异常。""")
    for stage, (name, _) in STAGES.items():
        lines.extend(["", "### " + name, "",
                      "| 程序 | 异常席 / 出场席 | F 席 | E 席 | F 次 | 份额次 | 校验次 | 多席 F 次 | 多席 E 次 |",
                      "|---|---:|---:|---:|---:|---:|---:|---:|---:|"])
        for p, c in sorted(data[stage]["players"].items()):
            lines.append(f"| {p} | {c['hit']}/{c['n']} | {c['f_hit']} | {c['e_hit']} | {c['f']} | "
                         f"{c['share']} | {c['validation']} | {c['multi_f']} | {c['multi_e']} |")
    lines.append("""
## 复核范围

内部读取 17,088 份最终回放，以赛段和局号匹配，机甲先去掉赛段前缀。核对回放局号末段、种子、座序和同赛段程序身份及提交摘要的一致性。机甲核对胜队与双方剩余血量，另两款核对名次、击杀、得分及逐席 F/E。所有回放的截断标志均为假。对结算有异常的局再读 records，按席核对 F 的回合和类型以及 E 的条数。未搜索结算为零的局是否存在漏记。

公开[汇总](replay_faults.json)只保留赛段、账本程序标识及计数。运行 python -m analysis.replay_faults 可核对各席出场、重赛分母、计数关系及报告，并逐席复算击退和全明星的 F/E 与涉及局数，口径同[公开账本统计](FAULTS.md)。机甲异常、错误原文、同回合关系均依赖未公开回放，公开文件只能检查汇总一致性。加 --write 可重建本文。
""")
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write", action="store_true")
    args = parser.parse_args()
    report = render(read(DATA))
    if args.write:
        REPORT.write_text(report, encoding="utf-8", newline="\n")
    elif REPORT.read_text(encoding="utf-8") != report:
        raise SystemExit("报告与汇总不一致")
    print("REPLAY_FAULTS OK")


if __name__ == "__main__":
    main()
