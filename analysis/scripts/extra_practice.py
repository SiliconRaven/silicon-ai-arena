"""Reconcile earlier metadata samples with the public practice inventory."""
from collections import Counter

from analysis.datasets import load_records
from .practice_modern import (IDENTITY, compare, directions, edges, kind, load,
                              validate_batches)

CUP = {
    "archive-element-01": "DeepSeek", "archive-element-02": "DeepSeek API",
    "archive-element-03": "Doubao", "archive-element-04": "Doubao Max",
    "archive-element-05": "Neon", "archive-element-06": "Sol",
}
FLASH = "archive-element-07"
TOP = "archive-chain-01"


def pair_key(run_id, a, b):
    return run_id, a["practice_id"], b["practice_id"]


def all_refs(runs):
    return {pair_key(run_id, a, b): (a, b) for run_id, run in runs.items()
            for a, b in edges(run["practices"])}


def sample_pairs(runs, refs):
    pairs = all_refs(runs)
    chosen = {}
    for ref in refs:
        i = ref["run_id"]
        key = (i, ref["before_practice_id"], ref["after_practice_id"])
        if (any(type(n) is not int for n in key[1:]) or key in chosen or key not in pairs
                or any(ref[k] != runs[i][k] for k in IDENTITY)):
            raise ValueError("duplicate or invalid sample reference")
        chosen[key] = pairs[key]
    return chosen


def summarize(pairs):
    c = Counter()
    for a, b in pairs.values():
        group = kind(a, b)
        if group in ("same", "changed"):
            c[group] += 1
        else:
            compare(c, a["games"], b["games"], group)
    return c


def games(c, prefix):
    return sum(c[prefix + "game" + sign] for sign in "+0-")


def row(name, run, old=None):
    c = summarize(all_refs({run["run_id"]: run}))
    seq = run["practices"]
    matches = [m for r in seq for m in r["games"]]
    n = sum(r["status"] == "ok" for r in seq)
    selected = "—" if old is None else directions(old, "S")
    return (f"| {name} | {len(seq)}/{n} | {len(matches)}/{sum(m['rank']!=1 for m in matches)}/"
            f"{sum(m['fault_count']>0 for m in matches)} | {c['same']}/{c['changed']} | "
            f"{directions(c,'S')} | {directions(c,'W')} | {selected} |")


def archive(game):
    rows = load_records(game, "archive")
    runs = {}
    refs = {"pi": [], "chain_first": []} if game == "chain" else {"formal": [], "cup": []}
    coverage = []
    for r in rows:
        if r["record_type"] == "archive_run":
            if r.get("score_field") != ("points" if game == "element" else "score"):
                raise ValueError("invalid archive score field")
            if r["run_id"] in runs or any(r[k] is not None for k in ("task_id", "stage", "player_id")):
                raise ValueError("invalid archive run")
            validate_batches(r["practices"], game, archived=True)
            runs[r["run_id"]] = r
        elif r["record_type"] == "sample_pair" and r["sample"] in refs:
            refs[r["sample"]].append(r)
        elif r["record_type"] == "historical_coverage" and game == "chain":
            coverage.append(r)
        else:
            raise ValueError("unknown archive entry")
    if set(runs) != ({TOP} if game == "chain" else set(CUP) | {FLASH}):
        raise ValueError("archive run coverage changed")
    if len(coverage) != int(game == "chain"):
        raise ValueError("invalid coverage")
    return runs, refs, coverage


def sections():
    elem = load("element")
    chain_runs = load("chain")
    extra, elem_refs, _ = archive("element")
    chain_extra, chain_refs, _ = archive("chain")
    first = sample_pairs(elem, elem_refs["formal"])
    expected = {key for key, (a, b) in all_refs(elem).items()
                if elem[key[0]]["stage"] == "第一轮" and kind(a, b) == "S"}
    if first.keys() != expected:
        raise ValueError("first-round intersection changed")
    formal = summarize(first)
    pi = summarize(sample_pairs(chain_runs, chain_refs["pi"]))
    cup = {i: extra[i] for i in CUP}
    old_pairs = sample_pairs(cup, elem_refs["cup"])
    old = summarize(old_pairs)
    full = summarize(all_refs(cup))
    if (len(old_pairs), old["S"], formal["S"], pi["S"], pi["W"],
            games(pi, "S"), games(pi, "W")) != (42, 42, 83, 10, 8, 100, 76):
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
             "引擎和座位的核对标准。弱组缺地图标识。升平降按每次改版等权，非首按 rank≠1，"
             "故障按有 faults 的局计。最后一列是全部严格配对的子集。", "",
             "| 轮次 | 请求/成功 | 局/非首/故障 | 同版/换条件 | 严格升平降 | 弱升平降 | 旧表升平降 |",
             "|---|---:|---:|---:|---:|---:|---:|"]
    for i, name in CUP.items():
        lines.append(row("元素 cup1 · " + name, cup[i],
                         summarize({k: v for k, v in old_pairs.items() if k[0] == i})))
    lines.extend([row("元素 · DeepSeek Flash 1", extra[FLASH]), "",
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
                  "额外轮唯一无结果请求是查询对手。非首按 rank≠1，故障按有 faults 的局计。", "",
                  "| 轮次 | 请求/成功 | 局/非首/故障 | 同版/换条件 | 严格升平降 | 弱升平降 | 旧表升平降 |",
                  "|---|---:|---:|---:|---:|---:|---:|",
                  row("链球 · DSH 1214 下半场 cup1top8", chain_extra[TOP]), "",
                  "[补充数表](data/archive.json)中 pi 按启动及前后练习编号引用参赛档，"
                  "独立轮另列批次与逐局分数、名次、故障数。公开数表无法重验私有文件或证明旧表的抽样意图。"]
    lines.extend(["### 补充数表说明", "",
                  "[补充数表](data/archive.json)的 formal 引用参赛档，cup 引用本表早期六轮，"
                  "均按启动及前后练习编号关联。独立轮保留原始 points 分数、名次、故障数。"
                  "公开数表可复算配对和方向，无法重验私有文件或证明旧表的抽样意图。", ""])
    return {"链球大战": "\n".join(chain), "元素反应乱斗": "\n".join(lines)}


if __name__ == "__main__":
    from .practice import main
    main()
