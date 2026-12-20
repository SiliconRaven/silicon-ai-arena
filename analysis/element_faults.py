"""Check archived Element replay totals against the public ledger denominators."""
import argparse
from collections import Counter
import gzip
import io
import json
from pathlib import Path

from arena.ledger_element import STAGES, _checked

SUMMARY = Path(__file__).with_suffix(".json")
REPORT = SUMMARY.with_name("ELEMENT_FAULTS.md")
LABELS = {"r1": "第一轮", "r2": "第二轮", "helium": "Helium 补测"}


def validate(summary):
    expected = {prefix[:-2]: total for _, groups in STAGES.values() for prefix, total in groups}
    if set(summary) != set(expected):
        raise ValueError("回放分组不符")
    for key, games in expected.items():
        row = summary[key]
        if (row != dict(games=games, events=0, affected=0, quarantined=0)
                or any(type(n) is not int for n in row.values())):
            raise ValueError(f"{key} 未全覆盖或存在非零计数，不能按全员零故障报告")


def exposures(stage):
    counts = Counter()
    with gzip.GzipFile(fileobj=io.BytesIO(_checked(f"{stage}.jsonl.gz"))) as stream:
        for prefix, total in STAGES[stage][1]:
            for number in range(total):
                row = json.loads(stream.readline())
                if row["id"] != f"{prefix}{number:05d}":
                    raise ValueError("逐局编号不匹配")
                counts.update(row["seats"])
        if stream.readline():
            raise ValueError("存在额外局次")
    return counts


def render():
    summary = json.loads(SUMMARY.read_bytes())
    validate(summary)
    players = json.loads(_checked("standings.json"))["players"]
    seats = {stage: exposures(stage) for stage in STAGES}
    lines = [
        "# 元素反应乱斗的程序故障",
        "",
        "**正式两轮和 Helium 补测都没有记录到程序故障或隔离。** "
        "这些记录无法用程序故障解释名次变化，也不能排除策略错误、无效操作或练习阶段失败。",
        "",
        "| 赛段 | 已核回放 / 账本局数 | 出场席 | 故障事件 | 涉及局 | 隔离局 |",
        "|---|---:|---:|---:|---:|---:|",
    ]
    for stage, (_, groups) in STAGES.items():
        totals = Counter()
        for prefix, _ in groups:
            totals.update(summary[prefix[:-2]])
        lines.append(f"| {LABELS[stage]} | {totals['games']:,} / {sum(n for _, n in groups):,} "
                     f"| {seats[stage].total():,} | {totals['events']} | {totals['affected']} "
                     f"| {totals['quarantined']} |")
    lines += [
        "",
        "每格为受故障影响的出场席 / 全部出场席。每名选手每局占一席。"
        "各组事件总数均为零，因此每位出场选手的受影响席也为零，没有可细分的故障类型。"
        "补测包括陪测选手，单列且不计入正式排名。",
        "",
        "| 选手 | 第一轮 | 第二轮 | Helium 补测 |",
        "|---|---:|---:|---:|",
    ]
    for i, player in enumerate(players):
        cells = [f"0 / {counts[i]:,}" if counts[i] else "未出场" for counts in seats.values()]
        lines.append("| " + " | ".join([player["name"], *cells]) + " |")
    lines += [
        "",
        "## 证据与复核范围",
        "",
        "按[公开账本](../results/element.md)的局号前缀分五组，第二轮含基础组和 1004、1007 两组。"
        "去掉前缀后以局号定位原始回放，逐局核对地图、种子、选手座次、胜者、名次、终局 tick 与结束原因。"
        "所有账本局均能匹配。按回放 META.faultCount 计事件，并与 RSLT.faults 列表长度核对。"
        "正数局计入涉及局，RSLT.quarantined 单独统计。",
        "",
        "仓库只提供[五组计数](element_faults.json)。运行 `python -m analysis.element_faults` "
        "可校验公开账本文件、复算各人出场数并检查汇总覆盖率和本文一致性。"
        "公开账本没有上述故障字段，无法从中重新提取或独立证实原始回放的零计数。",
    ]
    return "\n".join(lines) + "\n"


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write", action="store_true", help="从已有公开汇总重写 Markdown")
    args = parser.parse_args(argv)
    report = render()
    if args.write:
        REPORT.write_text(report, encoding="utf-8", newline="\n")
    elif report != REPORT.read_text(encoding="utf-8"):
        parser.exit(1, "元素故障报告与汇总不一致。\n")
    print("元素故障汇总与公开账本分母核对通过。")


if __name__ == "__main__":
    main()
