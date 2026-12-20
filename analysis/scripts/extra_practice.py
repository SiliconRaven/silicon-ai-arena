"""Reconcile earlier metadata samples with the public practice inventory."""
import json
from collections import Counter

from analysis import HERE
from .practice_modern import compare, directions

NAMES = ["DeepSeek", "DeepSeek API", "Doubao", "Doubao Max", "Neon", "Sol"]


def edges(seq):
    previous = None
    for j, row in enumerate(seq):
        if not row[1]:
            if previous is not None:
                yield previous, j
            previous = j


def summarize(seqs, refs):
    c = Counter()
    seen = set()
    for i, j, k, _, _ in refs:
        seq = seqs[i]
        if (i, j, k) in seen or (j, k) not in edges(seq):
            raise ValueError("duplicate or non-adjacent reference")
        seen.add((i, j, k))
        a, b = seq[j], seq[k]
        if a[0] == b[0]:
            c["same"] += 1
        elif a[2] != b[2]:
            c["different"] += 1
        else:
            compare(c, a[4], b[4], "S" if a[3] and b[3] else "W")
    return c


def all_refs(seqs):
    return [(i, j, k, 0, 0) for i, seq in enumerate(seqs) for j, k in edges(seq)]


def games(c, prefix):
    return sum(c[prefix + "game" + sign] for sign in "+0-")


def row(name, seq, old=None):
    c = summarize([seq], all_refs([seq]))
    matches = [m for r in seq for m in r[4]]
    n = sum(r[1] == 0 for r in seq)
    selected = "—" if old is None else directions(old, "S")
    return (f"| {name} | {len(seq)}/{n} | {len(matches)}/{sum(m[1]!=1 for m in matches)}/"
            f"{sum(m[2]>0 for m in matches)} | {c['same']}/{c['different']} | "
            f"{directions(c,'S')} | {directions(c,'W')} | {selected} |")


def sections():
    data = json.loads((HERE / "data" / "extra_practice.json").read_bytes())
    main = json.loads((HERE / "data" / "practice_modern.json").read_bytes())
    elem = main["element"][1]
    records = json.loads((HERE.parent / "coding/records/element.json").read_bytes())
    first = [r for r in records if r["stage"] == "第一轮"]
    ids = list(dict.fromkeys(i for r in records for i in r["coding_round_ids"]))
    first_ids = {ids.index(i) for r in first for i in r["coding_round_ids"]}
    expected = {(i, j, k) for i, j, k, _, _ in all_refs(elem) if i in first_ids
                and elem[i][j][0] != elem[i][k][0] and elem[i][j][2] == elem[i][k][2]
                and elem[i][j][3] and elem[i][k][3]}
    if {tuple(r[:3]) for r in data["formal"]} != expected:
        raise ValueError("first-round intersection changed")
    formal = summarize(elem, data["formal"])
    pi = summarize(main["chain"][1], data["pi"])
    extra = [[r[1:] for r in seq] for seq in data["element"] + data["chain"]]
    cup = extra[:6]
    for i, j, k, a, b in data["cup"]:
        if [data["element"][i][idx][0] for idx in (j, k)] != [a, b]:
            raise ValueError("practice numbers changed")
    old = summarize(cup, data["cup"])
    full = summarize(cup, all_refs(cup))
    if (formal["S"], old["S"], pi["S"] + pi["W"]) != (83, 42, 18):
        raise ValueError("sample coverage changed")
    lines = ["## 元素早期样本", "",
             "旧表 125 对均为同条件且源码有变化，同版 0 对。两批计分字段不同，不合并计算。",
             "",
             f"- formal 的 {formal['S']} 对恰好等于参赛档第一轮全部严格配对，"
             f"共 {games(formal,'S')} 组对局，按整批 score 均分升/平/降 {directions(formal,'S')}。",
             f"- cup1 的 {old['S']} 对共 {games(old,'S')} 组对局，按整批 points 均分升/平/降 "
             f"{directions(old,'S')}，逐局 {directions(old,'Sgame')}。"
             "六轮均早于 formal，使用旧计分字段，未出现在参赛轮次索引中。不能确认属于另一场正式赛事。", "",
             "### 参赛索引外的独立记录", "",
             "每轮按相邻成功练习比较，先剔除同版，再剔除整批条件不同。沿用参赛档对对手、规则、"
             "引擎和座位的核对标准。弱组缺地图标识。升平降按每次改版等权，非首按 place≠1，"
             "故障按有 faults 的局计。最后一列是全部严格配对的子集。", "",
             "| 轮次 | 请求/成功 | 局/非首/故障 | 同版/换条件 | 严格升平降 | 弱升平降 | 旧表升平降 |",
             "|---|---:|---:|---:|---:|---:|---:|"]
    for i, name in enumerate(NAMES):
        lines.append(row("元素 cup1 · " + name, cup[i],
                         summarize(cup, [r for r in data["cup"] if r[0] == i])))
    lines.extend([row("元素 · DeepSeek Flash 1", extra[6]), "",
                  f"元素 cup1 六轮 71 条请求，70 条成功、510 局。全部严格配对 {full['S']} 次"
                  f"（{games(full,'S')} 组），升/平/降 {directions(full,'S')}。"
                  "旧表缺 DeepSeek、Doubao 各自第 1→2 次的两次提升，以及 DeepSeek API 第 14→15、"
                  "15→16 次的两次下降。后两对共用第 15 次练习，其中一局己方进程崩溃。"
                  "不能从旧表推断遗漏原因。Doubao Max 有一次请求参数错误。", "",
                  "元素另有 17 条 Kimi 续跑拷贝，"
                  "其中 12 条来自第一轮、5 条来自第二轮，原始时间、源码与结果相同。"
                  "另有 6 个替身轮共 12 条请求。这两类均排除。", "",
                  ])
    chain = ["## 链球番外旧样本", "",
                  "旧元数据有 352 条回放，无显式配对编号。按文件顺序把同轮连续的 36 批两两配对，"
                  "每批只用一次。逐条核验回放摘要、源码、席位、地图、种子、计分和程序指纹。"
                  f"重建的 18 对均已落入参赛档，严格 {pi['S']} 对（{games(pi,'S')} 组，"
                  f"升/平/降 {directions(pi,'S')}），缺对手指纹的弱配对 {pi['W']} 对"
                  f"（{games(pi,'W')} 组，升/平/降 {directions(pi,'W')}）。"
                  "这批样本全部提分，不能用来估算全体退步率。", "",
                  "### 参赛索引外的独立记录", "",
                  "额外轮唯一无结果请求是查询对手。非首按 place≠1，故障按有 faults 的局计。", "",
                  "| 轮次 | 请求/成功 | 局/非首/故障 | 同版/换条件 | 严格升平降 | 弱升平降 | 旧表升平降 |",
                  "|---|---:|---:|---:|---:|---:|---:|",
                  row("链球 · DSH 1214 下半场 cup1top8", extra[7]), "",
                  "[补充数表](../data/extra_practice.json)的 pi 行引用参赛档的轮索引、前后练习下标"
                  "（从零开始）和原练习编号。chain 每条为练习编号、源码编号、状态、条件编号、完整标记"
                  "和逐局列表。状态 0 成功、1 查询。逐局为原生分乘一万、名次、故障条数。"
                  "公开数表无法重验私有文件或证明旧表的抽样意图。"]
    lines.extend(["### 补充数表说明", "",
                  "[补充数表](../data/extra_practice.json)的 formal 和 cup 各行为轮索引、前后练习下标（从零开始）和原练习编号。"
                  "formal 引用主表，cup 引用本表元素前六轮。新增轮次按各游戏补充表排序，"
                  "每条为原练习编号、源码编号、状态、条件编号、完整标记和逐局列表。"
                  "状态 0 成功、1 查询、2 参数错误。逐局为原生分乘一万、名次、故障条数。"
                  "公开数表可复算配对和方向，无法重验私有文件或证明旧表的抽样意图。", ""])
    return {"链球大战": "\n".join(chain), "元素反应乱斗": "\n".join(lines)}


if __name__ == "__main__":
    from .practice import main
    main()
