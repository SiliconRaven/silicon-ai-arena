"""Audit anonymized practice batches using only the public checkout."""
import json
from collections import Counter
from fractions import Fraction
from operator import itemgetter
from statistics import median, mean

from analysis import HERE
from analysis.datasets import load_records

CAUSES = {
    "chain": "cliff_ko ball_ko self_cliff wall_ko slam_ko".split(),
    "element": ("zap fire fireball magma tornado chain fall jet strike burning "
                "spear flame gust surge iceball collapse").split(),
}


STATUS = ("ok", "opponent_list", "bad_request", "round_over", "compile_error")
IDENTITY = ("run_id", "task_id", "stage", "player_id")


def owner_map(game):
    records = json.loads((HERE.parent / "coding/records" / f"{game}.json").read_bytes())
    owners = {}
    for entry in records:
        task = entry["coding_round_ids"]
        for run in task:
            owners.setdefault(run, dict(run_id=run, task_id=task[0], stage=entry["stage"],
                                        player_id=entry["player"]))
    return owners


def units(score):
    if type(score) not in (int, float) or score != round(score, 4):
        raise ValueError("invalid native score precision")
    return round(score * 10000)


def validate_batches(seq, game, archived=False):
    if not isinstance(seq, list):
        raise ValueError("invalid practice list")
    previous = 0
    for p in seq:
        pid = p["practice_id"]
        valid = p["status"] == "ok"
        condition = p["condition_id"]
        if not (type(pid) is int and pid > previous and p["status"] in STATUS
                and type(p["version_id"]) is int and p["version_id"] > 0
                and type(p["complete_conditions"]) is bool and (valid or not p["complete_conditions"])
                and isinstance(p["games"], list) and bool(p["games"]) == valid
                and ((type(condition) is int and condition > 0) if valid else condition is None)):
            raise ValueError("invalid practice batch")
        previous = pid
        for m in p["games"]:
            units(m["score"])
            if type(m["rank"]) is not int or m["rank"] < 1:
                raise ValueError("invalid rank")
            fields = ("fault_count",) if archived else ("kills",)
            if not archived and game == "element":
                fields += ("rejected_casts",)
            if not archived and game == "chain" and m["rejected_casts"] is not None:
                raise ValueError("casting does not apply to chain")
            if any(type(m[field]) is not int or m[field] < 0 for field in fields):
                raise ValueError("invalid game count")
            if not archived and (not isinstance(m["down_causes"], list) or not m["down_causes"] or any(
                    cause is not None and cause not in CAUSES[game] for cause in m["down_causes"])):
                raise ValueError("unknown down cause")


def load(game):
    owners = owner_map(game)
    runs = {}
    conditions = {}
    for row in load_records(game, "practice"):
        run = row["run_id"]
        if (row["record_type"] != "practice_run" or row.get("score_field") != "score" or run in runs
                or owners.get(run) != {k: row[k] for k in IDENTITY}
                or any(type(row[k]) is not int or row[k] < 0 for k in ("copied_ok", "copied_no_result"))):
            raise ValueError("invalid practice run")
        validate_batches(row["practices"], game)
        for p in row["practices"]:
            shape = (len(p["games"]), p["complete_conditions"])
            if conditions.setdefault(p["condition_id"], shape) != shape:
                raise ValueError("inconsistent schedule")
        runs[run] = row
    if runs.keys() != owners.keys():
        raise ValueError("missing practice run")
    return {i: runs[i] for i in owners}


def edges(seq):
    previous = None
    for p in seq:
        if p["status"] == "ok":
            if previous is not None:
                yield previous, p
            previous = p


def kind(a, b):
    if a["version_id"] == b["version_id"]:
        return "same"
    if a["condition_id"] != b["condition_id"]:
        return "changed"
    return "S" if a["complete_conditions"] and b["complete_conditions"] else "W"


def differences(a, b):
    return [units(y["score"]) - units(x["score"]) for x, y in zip(a, b, strict=True)]


def build_revisions(game, runs):
    indices = Counter()
    rows = []
    for run_id, identity in owner_map(game).items():
        for a, b in edges(runs[run_id]["practices"]):
            if kind(a, b) != "S":
                continue
            indices[identity["task_id"]] += 1
            diffs = differences(a["games"], b["games"])
            total = sum(diffs)
            rows.append(dict(
                record_type="revision", **identity, revision_index=indices[identity["task_id"]],
                before_practice_id=a["practice_id"], after_practice_id=b["practice_id"],
                before_version_id=a["version_id"], after_version_id=b["version_id"],
                source_changed=True, loadout_changed=False, matched_games=len(diffs),
                score_delta_sum=total / 10000, score_delta_mean=round(total / (10000 * len(diffs)), 8),
                direction="up" if total > 0 else "down" if total < 0 else "flat"))
    return rows


def verify_revisions(game, runs, rows):
    expected = build_revisions(game, runs)
    key = itemgetter("task_id", "revision_index")
    if (len(rows) != len(expected) or any(
            json.dumps(x, sort_keys=True) != json.dumps(y, sort_keys=True)
            for x, y in zip(sorted(rows, key=key), sorted(expected, key=key)))):
        raise ValueError("strict revision mismatch")


def directions(c, prefix):
    return "/".join(str(c[prefix + s]) for s in "+0-")


def compare(c, a, b, prefix):
    diffs = differences(a, b)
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


def measure(run, game):
    seq = run["practices"]
    copies = run["copied_ok"] + run["copied_no_result"]
    c = Counter(raw=len(seq) + copies, copy=copies, runs=len(seq),
                versions=len({a["version_id"] for a in seq}), empty=int(not seq))
    for p in seq:
        c[STATUS.index(p["status"])] += 1
        for m in p["games"]:
            c["games"] += 1
            c["loss"] += m["rank"] != 1
            if game == "element":
                c["reject"] += m["rejected_casts"] > 0
            c["seats"] += len(m["down_causes"])
            for cause in m["down_causes"]:
                if cause:
                    c["downs"] += 1
                    c[cause] += 1
    for a, b in edges(seq):
        c["edges"] += 1
        group = kind(a, b)
        if group in ("same", "changed"):
            c[group] += 1
        else:
            compare(c, a["games"], b["games"], group)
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
    verify_revisions(game, payload, load_records(game, "revisions"))
    stats = {i: measure(payload[i], game) for i in ids}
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
            sequences = [[a for a in payload[i]["practices"] if a["status"] == "ok"] for i in key]
            sequences = [s for s in sequences if s]
            for x, y in zip(sequences, sequences[1:]):
                left, right = x[-1], y[0]
                boundary["all"] += 1
                if kind(left, right) == "S":
                    compare(boundary, left["games"], right["games"], "S")
            if game == "chain" and stage == "第一期下半场":
                for i in key:
                    seq = payload[i]["practices"]
                    for x, y in zip(seq, seq[1:]):
                        if x["status"] == y["status"] == "ok" and kind(x, y) == "S":
                            compare(legacy, x["games"], y["games"], "S")
            if "增补" in stage:
                extra.update(c)
            else:
                totals.update(c)
        rows.append(line(tag, c))
    if sum(map(len, owners)) != len(ids):
        raise ValueError("overlapping groups")
    n, ok, games = {"chain": (811, 757, 6914), "element": (1249, 1243, 9730)}[game]
    all_stats = totals + extra
    if (all_stats["raw"], all_stats[0] + sum(x["copied_ok"] for x in payload.values())) != (n, ok):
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
                       "[首届历史清单](#首届历史清单)的全部 98 对，已按轮次与练习编号核对，不能相加。新增一对为 GLM 第 5 和 7 次练习，跳过第 6 次参数错误。"
                       "番外上半场内置对手缺程序哈希，只列为弱配对。811 条有 809 份结果文件，缺少的两份为同一到时记录及其续跑拷贝。", "",
                       "**对照旧口径**（首届下半场，要求两次练习之间没有无结果请求）", "", *details(legacy), ""])
    return result + ["## 逐条目", "", *HEADER, *rows, ""]


def sections():
    notes = ["## 配对口径", "",
             "一次改版取同一次启动中相邻两次成功练习，跳过无结果请求，不跨续跑。"
             "先剔除同源码，再剔除整批条件不同的修改。后者也可能有部分相同局，未拿来推断改版效果。"
             "余下按同条件逐局对齐，用记录的 score 比较整批均分，每次改版等权。"
             "条件包括地图、种子、模式、己方座位、有序对手身份与队伍、规则和引擎哈希、预算。"
             "严格组还核对所有对手程序哈希，缺指纹的单列。"
             "同一版本可多次出现，回退也算修改。自选练习和运行波动限制了因果解释。", "",
             "阶段行展示该阶段引用的全部编程档，复用行可回查但合计只算一次。"
             "按原轮和开始时间去掉续跑或跨轮拷贝。版本数为每次启动中不同源码数之和，含无结果，按文件摘要区分。"
             "查询专指 opponents=list，参数为其余 bad_request，到时为 round_over。"
             "无记录不代表没练习。非首按 rank≠1，倒下按己方席位，组队局可有两人。"
             "参赛档成功练习的逐局 faults 均为空。所列练习的源码文件均通过摘要核对，成功局均读到回放元数据。四位小数敏感性检查按前后各最多 0.00005 的舍入误差设定，不代表引擎内部精度。练习不并入正式榜。", ""]
    notes.extend(["[逐轮练习](data/practice.json)按 run_id 关联启动记录，practice_id 是原始练习编号。"
                  "同条件批次的逐局顺序一致，按原生分计算差值。"
                  "[严格配对](data/revisions.json)按任务和改版编号逐条复算，含前后版本及练习编号。"
                  "编号只表达游戏内相等关系。公开数据能重算筛选和分布，无法重新验证私有回放及文件摘要。", ""])
    return {
        title: "\n".join([*notes, "## 参赛档练习", "", *summarize(game, load(game))])
        for game, title in (("chain", "链球大战"), ("element", "元素反应乱斗"))
    }


if __name__ == "__main__":
    from .practice import main
    main()
