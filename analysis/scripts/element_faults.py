"""Check archived Element replay totals against the public ledger denominators."""
from collections import Counter
import gzip
import io
import json

from analysis.datasets import load_records
from arena.ledger_element import STAGES, _checked

LABELS = {"r1": "第一轮", "r2": "第二轮", "helium": "Helium 补测",
          "opus56": "Claude Opus 5.6 补测"}


def by_group(records):
    groups = {prefix: stage for stage, (_, parts) in STAGES.items() for prefix, _ in parts}
    summary = {}
    for record in records:
        row = record.copy()
        prefix = row.pop("match_id_prefix", None)
        if (row.pop("record_type", None) != "replay_group" or prefix not in groups
                or row.pop("stage_id", None) != groups[prefix] or prefix in summary):
            raise ValueError("回放赛段或组别不符")
        summary[prefix] = row
    return summary


def validate(summary):
    expected = {prefix: total for _, groups in STAGES.values() for prefix, total in groups}
    if set(summary) != set(expected):
        raise ValueError("回放分组不符")
    for key, games in expected.items():
        row = summary[key]
        if (row != dict(match_count=games, fault_count=0, affected_match_count=0, quarantined_match_count=0)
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
    summary = by_group(load_records("element", "faults"))
    validate(summary)
    players = json.loads(_checked("standings.json"))["players"]
    seats = {stage: exposures(stage) for stage in STAGES}
    lines = [
        "**正式两轮和两次补测都没有记录到程序故障或隔离。** "
        "这些记录无法用程序故障解释名次变化，也不能排除策略错误、无效操作或练习阶段失败。",
        "",
        "| 赛段 | 已核回放 / 账本局数 | 出场席 | 故障事件 | 涉及局 | 隔离局 |",
        "|---|---:|---:|---:|---:|---:|",
    ]
    for stage, (_, groups) in STAGES.items():
        totals = Counter()
        for prefix, _ in groups:
            totals.update(summary[prefix])
        lines.append(f"| {LABELS[stage]} | {totals['match_count']:,} / {sum(n for _, n in groups):,} "
                     f"| {seats[stage].total():,} | {totals['fault_count']} | {totals['affected_match_count']} "
                     f"| {totals['quarantined_match_count']} |")
    lines += [
        "",
        "每格为受故障影响的出场席 / 全部出场席。每名选手每局占一席。"
        "各组事件总数均为零，因此每位出场选手的受影响席也为零，没有可细分的故障类型。"
        "补测包括陪测选手，单列且不计入正式排名。"
        "Claude Opus 5.6 补测有 23 局因机器负载过高、有程序超出 CPU 预算而整局重打，这里统计的是重打后的结果。",
        "",
        "| 选手 | " + " | ".join(LABELS.values()) + " |",
        "|---" + "|---:" * len(LABELS) + "|",
    ]
    for i, player in enumerate(players):
        cells = [f"0 / {counts[i]:,}" if counts[i] else "未出场" for counts in seats.values()]
        lines.append("| " + " | ".join([player["name"], *cells]) + " |")
    lines += [
        "",
        "## 证据与复核范围",
        "",
        "按[公开账本](../../../results/element.md)的局号前缀分六组，第二轮含基础组和 1004、1007 两组。"
        "去掉前缀后以局号定位原始回放，逐局核对地图、种子、选手座次、胜者、名次、终局 tick 与结束原因。"
        "所有账本局均能匹配。Claude Opus 5.6 补测的回放没有写地图名，地图取自赛程。按回放 META.faultCount 计事件，并与 RSLT.faults 列表长度核对。"
        "正数局计入涉及局，RSLT.quarantined 单独统计。",
        "",
        "仓库只提供[六组计数](data/faults.json)。运行 `python -m analysis.faults` "
        "可校验公开账本文件、复算各人出场数并检查汇总覆盖率和本文一致性。"
        "公开账本没有上述故障字段，无法从中重新提取或独立证实原始回放的零计数。",
    ]
    return "\n".join(lines) + "\n"


if __name__ == "__main__":
    from analysis.faults import main
    main()
