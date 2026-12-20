"""Verify the public per-launch audit against the coding index and render it."""
import argparse
import json
from collections import Counter

from analysis import HERE

GAMES = ("chain", "escort", "element", "mech", "knockback")
KINDS = ("build", "edit", "read", "shell")
ENDS = ("harness_exited", "explicit_finish", "harness_failed", "docker_interrupted",
        "no_exit_after_result", "hard_limit", "operator_stop")
EVENTS = ("rate_limit", "api_retry", "network_resume", "harness_error", "submission_restored")


def read(path):
    return json.loads(path.read_text(encoding="utf-8"))


def index():
    expected = {}
    following = {}
    for game in GAMES:
        for record in read(HERE.parent / "coding" / "records" / f"{game}.json"):
            keys = [(game, run) for run in record["coding_round_ids"]]
            for key in keys:
                if expected.setdefault(key, record["harness"]) != record["harness"]:
                    raise ValueError("ambiguous harness")
            for i, key in enumerate(keys):
                following.setdefault(key, set()).update(keys[i+1:])
    return expected, following


def verify(rows, expected):
    seen = set()
    for row in rows:
        key = row["game"], row["run"]
        if (set(row) != {"game", "run", "harness", "end", "valid", "counts", "last", "later", "zero", "events"}
                or key in seen or expected.get(key) != row["harness"] or row["end"] not in ENDS
                or row["valid"] != 1):
            raise ValueError("unexpected launch")
        seen.add(key)
        c = Counter(row["counts"])
        later, zero = set(row["later"]), set(row["zero"])
        if (set(c) - set(KINDS) - {"results", "positive", "negative", "unknown", "codes",
                                     "excluded", "diagnostics", "timeout"}
                or set(row["events"]) - set(EVENTS)
                or any(type(n) != int or n < 0 for n in [*c.values(), *row["events"].values()])
                or c["results"] != c["positive"] + c["negative"] + c["unknown"]
                or c["negative"] != sum(c[k] for k in KINDS) + c["excluded"]
                or c["codes"] > c["results"] - c["unknown"]
                or c["diagnostics"] > c["build"] + c["shell"]
                or c["timeout"] > c["negative"] - c["excluded"]
                or not zero <= later <= {k for k in KINDS if c[k]}
                or not set(row["last"]) <= later
                or len(later) > c["positive"] or len(zero) > c["codes"]):
            raise ValueError("inconsistent tool counts")
    if seen != set(expected):
        raise ValueError("missing launch")


def game_section(game):
    """Keep process failures separate from faults recorded by the match judge."""
    header = "## 编程工具与续跑"
    if game in ("dungeon", "smash"):
        return (header + "\n\n本期只核对到部分结束状态，缺少可逐次分类的工具返回记录。"
                "无法计算工具异常次数。")
    if game not in GAMES:
        raise ValueError(f"Unknown coding archive {game}")
    expected, following = index()
    data = read(HERE / "data" / "tool_failures.json")
    verify(data, expected)
    rows = [r for r in data if r["game"] == game]
    c = sum((Counter(r["counts"]) for r in rows), Counter())
    covered = sum(bool(r["counts"].get("results")) for r in rows)
    affected = sum(any(r["counts"].get(k) for k in KINDS) for r in rows)
    lines = [
        header, "",
        f"共 {len(rows)} 次启动，{covered} 次留有工具结果。{c['results']:,} 条结果中，"
        f"{c['unknown']:,} 条状态未知，{c['negative']} 条返回非零退出码或明确失败。排除探测和无法分类的"
        f" {c['excluded']} 条后，{affected} 次启动中有 {c['negative'] - c['excluded']} 条疑似操作失败。", "",
        "| 操作 | 疑似失败次数 | 涉及启动 | 最后一次异常后有同类成功的启动 |",
        "|---|---:|---:|---:|",
    ]
    for k, label in zip(KINDS, ("构建", "编辑", "读取", "其他命令"), strict=True):
        hits = sum(bool(r["counts"].get(k)) for r in rows)
        later = sum(k in r["last"] for r in rows)
        lines.append(f"| {label} | {c[k]} | {hits} | {later} |")
    ends = Counter(r["end"] for r in rows)
    closed = {(game, r["run"]) for r in rows if r["end"] in ENDS[:2]}
    recovered = sum(bool(following[game, r["run"]] & closed) for r in rows if r["end"] not in ENDS[:2])
    reasons = ("正常退出", "显式结束", "客户端失败", "容器中断", "出结果后未退出", "达到硬限", "人工停止")
    lines += ["", "、".join(f"{label} {ends[k]} 次" for k, label in zip(ENDS, reasons, strict=True)
                             if ends[k]) + "。"]
    if len(rows) != len(closed):
        lines[-1] += (f"未正常退出或显式结束的 {len(rows)-len(closed)} 次中，"
                      f"{recovered} 次在同一任务内另有后续启动正常退出或显式结束。")
    lines += ["", "后续同类操作成功不保证修复了同一缺陷。详见[编程工具统计方法](../METHODOLOGY.md#编程期工具异常与续跑)。"]
    return "\n".join(lines)


def render(rows, following):
    missing = [x for x in rows if not x["counts"].get("results")]
    lines = ["## 编程期工具异常与续跑", "",
             "五款游戏按游戏和公开 coding_round_ids 去重。共享启动只算一次，续跑分开。"
             "每次启动可用 tool_failures.json 的 game、run 回查 coding/records 中全部关联选手和阶段。"
             "另外两款缺少同口径过程记录。", "",
             f"{len(missing)} 次启动未见结果，其中 {sum(x['end'] == 'harness_failed' for x in missing)} 次"
             "以客户端失败结束。无工具结果不能解读为零异常。", "",
             "### 从工具结果到异常候选", "",
             "仅取客户端输出流的终态记录，按出现次数计，不合并重试。没有终态的请求不在分母。"
             "整数退出码非零或显式失败、打断即负向，失败优先。其余零码或显式成功为正向，缺证据为未知。"
             "有退出码是结果的子集。剔除未分类工具、命令缺失及含搜索、比较、条件探测的命令，"
             "包括可能同时构建的复合命令。其余负向计候选，仍可能包含预期非零或环境问题。", ""]

    def table(labels, records):
        lines.append("|" + labels + "|")
        lines.append("|---" + "|---:" * labels.count("|") + "|")
        for record in records:
            lines.append("|" + "|".join(map(str, record)) + "|")
        lines.append("")

    def groups(field, labels):
        return [(label, [x for x in rows if x[field] == label]) for label in labels] + [("总计", rows)]

    games = groups("game", GAMES)

    def flow(label, data):
        c = sum((Counter(r["counts"]) for r in data), Counter())
        return [label, len(data), sum(bool(r["counts"].get("results")) for r in data),
                *(c[k] for k in ("results", "codes", "unknown", "positive", "negative", "excluded")),
                c["negative"] - c["excluded"], sum(any(k in r["counts"] for k in KINDS) for r in data)]

    for group in (games, groups("harness", sorted({x["harness"] for x in rows}))):
        table("范围|启动|有结果启动|结果|有退出码|未知|正向|负向|剔除|候选|涉及启动",
              (flow(label, data) for label, data in group))
    lines.extend(["Codex、OpenCode、Pi、Qoder、Grok 可取部分退出码。其余主要依赖工具状态或错误标志。"
                  "Kimi 的工具消息仅计未知。成功标志可能只表示工具返回，不能跨客户端据此排名。", "",
                  "### 编程操作与后续结果", "",
                  "构建按命令中编译器或构建工具名识别，编辑、读取按专用工具名识别，其余保留命令另计。"
                  "诊断仅匹配负向命令输出中的带位置编译错误或链接错误，超时仅匹配负向候选中的明确英文超时提示。"
                  "两项为附加线索，可与分类重叠。输出可能引用旧日志，命令也可能包含多个操作。", ""])
    table("游戏|构建|编辑|读取|其余命令|编译链接诊断|超时提示",
          ([label, *(sum(r["counts"].get(k, 0) for r in data)
                     for k in (*KINDS, "diagnostics", "timeout"))] for label, data in games))
    lines.extend(["下表按启动计数。同一次启动中，至少一次候选之后出现同类正向即计后续正向。"
                  "其中明确返回零码另列。末列进一步要求在该类最后一次候选之后仍有正向。并行操作按日志顺序，无法证明重试了同一输入、修复了缺陷或最终版本通过。", ""])
    table("类别|出现候选|后续正向|其中明确零码|末次候选后正向",
          ([name, sum(bool(x["counts"].get(k)) for x in rows), sum(k in x["later"] for x in rows),
            sum(k in x["zero"] for x in rows), sum(k in x["last"] for x in rows)] for k, name in zip(KINDS, ("构建", "编辑", "读取", "其余命令"))))
    lines.extend(["### 赛务与客户端", "",
                  "结束原因按启动元数据，显式结束单列。末列只统计前两类以外、同一公开条目内后续启动"
                  "出现正常退出或显式结束的原启动数。连续失败可对应同一次后续结束。"
                  "全部启动的归档 valid 标志为真，无法由此证明当次新交卷、策略正确或比赛有效。", ""])
    closed = {(x["game"], x["run"]) for x in rows if x["end"] in ENDS[:2]}
    table("游戏|正常退出|显式结束|客户端失败|容器中断|出结果后未退|硬限|人工停止|后续正常或显式结束",
          ([label, *(sum(x["end"] == e for x in data) for e in ENDS),
            sum(bool(following[x["game"], x["run"]] & closed) for x in data if x["end"] not in ENDS[:2])]
           for label, data in games))
    lines.extend(["以下按出现对应事件的启动数计，可重叠。前三款读取工作阶段状态，后两款读取事件类型。"
                  "限流事件可能只是配额通知，恢复旧交卷也不表示本次提交成功。零表示未见该标签。", ""])
    table("游戏|限流标签|接口重试|网络续跑|客户端错误|恢复交卷",
          ([label, *(sum(bool(x["events"].get(e)) for x in data) for e in EVENTS)] for label, data in games))
    lines.append("运行 `python -m analysis.tool_failures` 可核对[逐次启动汇总](data/tool_failures.json)、"
                 "分类加总、后续状态约束和本文。追加 `--write` 重建报告。原始日志和提取步骤留在私有环境。")
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write", action="store_true")
    args = parser.parse_args()
    rows = read(HERE / "data" / "tool_failures.json")
    expected, following = index()
    verify(rows, expected)
    report = render(rows, following)
    path = HERE / "METHODOLOGY.md"
    source = path.read_text(encoding="utf-8")
    start, end = "<!-- tool-audit -->", "<!-- /tool-audit -->"
    if source.count(start) != 1 or source.count(end) != 1 or source.index(start) >= source.index(end):
        raise ValueError("Missing or repeated audit section")
    report = source.split(start)[0] + start + "\n\n" + report + "\n" + end + source.split(end)[1]
    if args.write:
        path.write_text(report, encoding="utf-8", newline="\n")
    elif path.read_text(encoding="utf-8") != report:
        raise SystemExit("stale tool failure report")
    print(f"Verified {len(rows)} launches")


if __name__ == "__main__":
    main()
