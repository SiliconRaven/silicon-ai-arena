"""Audit anonymized practice batches using only the public checkout."""
import argparse
import json
from collections import Counter
from pathlib import Path
from fractions import Fraction
from statistics import median, mean

HERE = Path(__file__).resolve().parent
REPORT = HERE / "PRACTICE_MODERN.md"
CAUSES = {
    "chain": "cliff_ko ball_ko self_cliff wall_ko slam_ko".split(),
    "element": ("zap fire fireball magma tornado chain fall jet strike burning "
                "spear flame gust surge iceball collapse").split(),
}


def directions(c, prefix):
    return "/".join(str(c[prefix + s]) for s in "+0-")


def compare(c, a, b, prefix):
    diffs = [y[0] - x[0] for x, y in zip(a, b, strict=True)]
    total = sum(diffs)
    if prefix == "S":
        c["delta", Fraction(total, len(diffs) * 10000)] += 1
    sign = "+" if total > 0 else "-" if total < 0 else "0"
    c[prefix + sign] += 1
    c[prefix] += 1
    c[prefix + "mixed"] += min(diffs) < 0 < max(diffs)
    c[prefix + "masked"] += total < 0 < max(diffs)
    c[prefix + "local"] += total > 0 > min(diffs)
    for d in diffs:
        c[prefix + "game" + ("+" if d > 0 else "-" if d < 0 else "0")] += 1


def measure(seq, copies, game):
    c = Counter(raw=len(seq) + sum(copies), copy=sum(copies), runs=len(seq),
                versions=len({a[0] for a in seq}), empty=int(not seq))
    previous = None
    for v, status, batch, strong, games in seq:
        if not (v > 0 and status in range(5) and strong in (0, 1)
                and bool(games) == (status == 0) == (batch > 0)):
            raise ValueError("invalid batch")
        c[status] += 1
        if status:
            continue
        for score, place, deaths, kills, rejects in games:
            if place < 1 or min(kills, rejects) < 0 or not deaths:
                raise ValueError("invalid result")
            c["games"] += 1
            c["loss"] += place != 1
            c["reject"] += rejects > 0
            c["seats"] += len(deaths)
            for death in deaths:
                if death:
                    c["downs"] += 1
                    c[CAUSES[game][death - 1]] += 1
        if previous:
            old_v, _, old_batch, old_strong, old_games = previous
            c["edges"] += 1
            if old_v == v:
                c["same"] += 1
            elif old_batch != batch:
                c["changed"] += 1
            else:
                compare(c, old_games, games, "S" if strong and old_strong else "W")
        previous = v, status, batch, strong, games
    return c


def line(label, c):
    return (f"| {label} | {c['raw']}/{c['copy']} | {c['runs']}/{c[0]} | "
            f"{c[1]}/{c[2]}/{c[3]}/{c[4]} | {c['versions']} | "
            f"{c['games']}/{c['loss']}/{c['downs']} | {c['edges']}/{c['same']}/{c['changed']} | "
            f"{directions(c, 'S')} | {directions(c, 'W')} |")


HEADER = [
    "| 阶段或选手 | 原始/拷贝 | 独立/成功 | 查询/参数/到时/编译 | 版本 | 局/非首/倒下 | 相邻/同版/换条件 | 严格升平降 | 弱升平降 |",
    "|---|---:|---:|---:|---:|---:|---:|---:|---:|",
]


def effect(c):
    values = [key[1] for key, n in c.items() if isinstance(key, tuple)
              and key[0] == "delta" for _ in range(n)]
    tied = sum(abs(v) <= Fraction(1, 10000) for v in values)
    pos = sum(v > Fraction(1, 10000) for v in values)
    return (f"严格组每次改版的均分差（后减前，原生分）中位数 {float(median(values)):+.6f}，"
            f"均值 {float(mean(values)):+.6f}。若把绝对差 ≤0.0001 的改版计平，"
            f"升/平/降为 {pos}/{tied}/{len(values)-pos-tied}。")


def details(c):
    result = []
    for key, name in (("S", "严格"), ("W", "弱")):
        if c[key]:
            result.append(f"- {name}配对 {c[key]} 次，整批均分升/平/降 {directions(c,key)}，"
                          f"逐局升/平/降 {directions(c,key+'game')}。"
                          f"{c[key+'mixed']} 次有升有降，"
                          f"{c[key+'masked']} 次总体下降但至少一局提分，"
                          f"{c[key+'local']} 次总体提分但至少一局退步。")
    if c["S"]:
        result.append("- " + effect(c))
    return result


def summarize(game, payload):
    records = json.loads((HERE.parent / "coding/records" / f"{game}.json").read_bytes())
    ids = list(dict.fromkeys(i for r in records for i in r["coding_round_ids"]))
    copies, data = payload
    stats = {i: measure(seq, cp, game)
             for i, cp, seq in zip(ids, copies, data, strict=True)}
    stages, owners, totals, rows = {}, {}, Counter(), []
    extra = Counter()
    boundary = Counter()
    legacy = Counter()
    for r in records:
        stage, player = r["stage"], r["player"]
        key = tuple(r["coding_round_ids"])
        c = sum((stats[i] for i in key), Counter())
        stages.setdefault(stage, Counter()).update(c)
        tag = f"{stage} · {player}"
        if key in owners:
            tag += f"（复用 {owners[key]}）"
        else:
            owners[key] = tag
            sequences = [[a for a in data[ids.index(i)] if not a[1]] for i in key]
            sequences = [s for s in sequences if s]
            for x, y in zip(sequences, sequences[1:]):
                left, right = x[-1], y[0]
                boundary["all"] += 1
                if left[0] != right[0] and left[2] == right[2] and left[3] and right[3]:
                    compare(boundary, left[4], right[4], "S")
            if game == "chain" and stage == "第一期下半场":
                for i in key:
                    seq = data[ids.index(i)]
                    for x, y in zip(seq, seq[1:]):
                        if not x[1] and x[0] != y[0] and x[2] == y[2] and x[3] and y[3]:
                            compare(legacy, x[4], y[4], "S")
            if "增补" in stage:
                extra.update(c)
            else:
                totals.update(c)
        rows.append(line(tag, c))
    if sum(map(len, owners)) != len(ids):
        raise ValueError("overlapping groups")
    n, ok, games = {"chain": (811, 757, 6914), "element": (1249, 1243, 9730)}[game]
    all_stats = totals + extra
    if (all_stats["raw"], all_stats[0] + sum(x[0] for x in copies)) != (n, ok):
        raise ValueError("record coverage changed")
    result = [f"共 {len(records)} 个参赛条目，{len(owners)} 个编程任务，{len(ids)} 次启动，"
              f"其中 {all_stats['empty']} 次没有新练习记录。原始 {n} 条中成功 {ok} 条，"
              f"含拷贝共 {games} 局。去重后，" + ("含增补" if extra else "") +
              f"共 {all_stats['runs']} 条、{all_stats[0]} 成功、{all_stats['games']} 局。", "",
              *HEADER, *(line(k, v) for k, v in stages.items()),
              line("去重合计（排除增补）" if extra else "去重合计", totals), ""]
    for title, c in [("去重合计", totals), ("仅增补", extra)]:
        if not c:
            continue
        result.extend([f"**{title}**（{c['seats']} 个己方席位，倒下 {c['downs']} 次）", "",
                       *details(c), "- 倒下原因按原始标签统计，" +
                       "、".join(f"{k} {c[k]}" for k in CAUSES[game] if c[k]) + "。", ""])
        if game == "element":
            result.extend([f"{c['games']} 局中 {c['reject']} 局有施法拒绝记录。"
                           "拒绝可能来自眩晕等状态，不能直接归为程序故障。", ""])
    result.extend([f"按编程档顺序连接有成功记录的续跑轮，会多出 {boundary['all']} 个相邻边界，"
                   f"其中严格可比 {boundary['S']} 次（升/平/降 {directions(boundary,'S')}），未并入主表。", ""])
    if game == "chain":
        result.extend(["第一期上半场 16 个条目均无练习记录。第一期下半场 99 对严格配对包含"
                       "[旧报告](REVISIONS.md)的全部 98 对，已按轮次与练习编号核对，不能相加。新增一对为 GLM 第 5 和 7 次练习，跳过第 6 次参数错误。"
                       "番外上半场内置对手缺程序哈希，只列为弱配对。811 条有 809 份结果文件，缺少的两份为同一到时记录及其续跑拷贝。", "",
                       "**对照旧口径**（首届下半场，要求两次练习之间没有无结果请求）", "", *details(legacy), ""])
    return result + ["### 逐条目", "", *HEADER, *rows, ""]


def render():
    data = json.loads((HERE / "practice_modern.json").read_bytes())
    lines = ["# 链球与元素练习改版复盘", "",
             "[链球大战](#链球大战) · [元素反应乱斗](#元素反应乱斗) · [旧存档对照](EXTRA_PRACTICE.md)", "",
             "一次改版取同一次启动中相邻两次成功练习，跳过无结果请求，不跨续跑。"
             "先剔除同源码，再剔除整批条件不同的修改。后者也可能有部分相同局，未拿来推断改版效果。"
             "余下按同条件逐局对齐，用记录的 score 比较整批均分，每次改版等权。"
             "条件包括地图、种子、模式、己方座位、有序对手身份与队伍、规则和引擎哈希、预算。"
             "严格组还核对所有对手程序哈希，缺指纹的单列。"
             "同一版本可多次出现，回退也算修改。自选练习和运行波动限制了因果解释。", "",
             "阶段行展示该阶段引用的全部编程档，复用行可回查但合计只算一次。"
             "按原轮和开始时间去掉续跑或跨轮拷贝。版本数为每次启动中不同源码数之和，含无结果，按文件摘要区分。"
             "查询专指 opponents=list，参数为其余 bad_request，到时为 round_over。"
             "无记录不代表没练习。非首按 place≠1，倒下按己方席位，组队局可有两人。"
             "两款游戏成功练习的逐局 faults 均为空。所列练习的源码文件均通过摘要核对，成功局均读到回放元数据。四位小数敏感性检查按前后各最多 0.00005 的舍入误差设定，不代表引擎内部精度。练习不并入正式榜。", ""]
    for game, title in (("chain", "链球大战"), ("element", "元素反应乱斗")):
        lines.extend([f"## {title}", "", *summarize(game, data[game])])
    lines.extend(["## 复核", "",
                  "运行 `python -m analysis.practice_modern` 只读核对，追加 `--write` 重建本文。"
                  "公开数表按 coding/records 中 coding_round_ids 首现顺序排列，每游戏含拷贝计数（成功、无结果）和逐轮原生练习序列。"
                  "每条依次为源码编号、状态（0 成功，1 至 4 对应表中四类）、整批条件编号、完整指纹标志、按条件排序的局列表。"
                  "每局为原生分乘一万、名次、己方倒下原因编号列表（0 存活，其余按模块 CAUSES 从 1 编号）、击杀、拒绝数。"
                  "编号只表达游戏内相等关系。公开数据能重算筛选和分布，无法重新验证私有回放及文件摘要。", ""])
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--write", action="store_true")
    args = parser.parse_args()
    body = render()
    if args.write:
        REPORT.write_text(body, encoding="utf8", newline="\n")
    elif REPORT.read_text(encoding="utf8") != body:
        raise SystemExit("practice report differs")
    print("practice_modern OK")


if __name__ == "__main__":
    main()
