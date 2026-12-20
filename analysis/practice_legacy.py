"""Audit the anonymized practice aggregates and render their Chinese report."""
import argparse
import json
from collections import Counter
from pathlib import Path
from statistics import mean, median

DATA = Path(__file__).with_suffix(".json")
REPORT = DATA.with_name("PRACTICE_LEGACY.md")
GAMES = {"mech": "机甲大战", "knockback": "击退擂台"}


def validate(data):
    for game, expected in (("mech", (32, 34, 6552, 3893, 521)),
                           ("knockback", (20, 25, 5481, 2768, 233))):
        group = data[game]
        rows = group["rows"]
        total = Counter()
        for row in rows:
            c = Counter(row["counts"])
            total.update(c)
            changes = row["changes"]
            pairs = c["gain"] + c["flat"] + c["loss"]
            equations = [
                (c["raw"], c["games"] + c["repeat"] + c["carry"]),
                (c["games"], c["replay"]),
                (c["games"], c["single"] + c["multi"] + c["none"]),
                (c["single"], c["eligible"]),
                (c["fault"] + c["failed"], c["same"] + c["other"] + c["unresolved"]),
                (c["shared"], pairs + c["overlap"] + c["unchanged"]),
                (c["edges"], max(0, c["single_versions"] - 1)),
                (c["edges"], len(changes)),
                (pairs, sum(v["n"] for v in changes)),
                (c["matched"], sum(v["n"] > 0 for v in changes)),
                (c["points"], sum(v["points"] for v in changes)),
                (c["code_pairs"], sum(v["n"] for v in changes if v["source"])),
                (c["code_delta"], sum(v["points"] for v in changes if v["source"])),
                (c["flip"], sum(v["points"] * v["raw_delta"] < 0 for v in changes)),
            ]
            for name, field, selected in [
                ("up even down", "points", [v for v in changes if v["n"]]),
                ("weak_up weak_flat weak_down", "raw_delta", changes),
            ]:
                for key, sign in zip(name.split(), (1, 0, -1)):
                    equations.append((c[key], sum((v[field] > 0) - (v[field] < 0) == sign
                                                   for v in selected)))
            if any(a != b for a, b in equations) or not (
                0 <= c["untested"] <= c["submission"] <= c["versions"]
                and c["single_versions"] <= c["tested"] <= c["versions"]
                and c["seat_timeout"] <= c["fault"] <= c["seats"]
                and c["seat_error"] <= c["fault"]
                and all(0 <= v['clean_n'] <= v['n'] for v in changes)
            ):
                raise ValueError((game, row["player"], row["stage"]))
        if (len(rows), total["starts"], total["raw"], total["games"], group["distinct"]) != expected:
            raise ValueError(game)


def summary(changes):
    values = [v["points"] / v["n"] for v in changes if v["n"]]
    if not values:
        return "—"
    return f"{mean(values):+.2f}"


def render(data):
    validate(data)
    lines = [
        "# 机甲大战与击退擂台的练习和改版",
        "",
        "按首次出现的比赛 ID 归属轮次，先排除跨轮带入，再合并同轮续跑和补时。机甲第二轮兼做单人双机，按编程任务只计一次。终版指最后一次启动的 practice.final 主提交，单人双机不另推断交卷覆盖。",
        "",
        "版本按程序指纹区分，表内档数含带入版本。练过指本轮新场次中有对应版本的非基线、非旧版陪练席，可能包括自建陪练。新提交指首次记录时间不早于本轮启动、来源含 submission 的版本，可能包括轮询截取的中间状态。未练仅表示没在这些席位出现。",
        "",
        "逐场从回放核对种子及名次。异常席指 faults 非空或 program_errors 非零，超时与程序错误可重叠。服务失败另计。每个异常席或失败请求结束后，在同任务找无异常的练习席，优先计同指纹再现，其次计仅其他版本，最后计未见。多次异常可能共用一次后续记录，无法断言修复，也不能将超时直接归因于策略。",
        "",
        "改版比较只用恰有一个上述练习席的场次。按首次开赛给不同版本排序，相邻版本构成一次比较，可能跨分支。粗比用各自所有单席练习均分。严格比较固定本地或服务环境、原生镜像字段、规则和版本、地图与出生信息、种子、时限、队伍和座位、其余各席二进制指纹与装备。每个版本每个条件取首次，排除前场尚未结束以及本席二进制和装备均相同的配对。",
        "",
        "分差为后版减前版。每次改版先对配对分差取平均，再按改版等权汇总。胜指机甲队伍获胜或击退名列第一。相邻版本会复用场次，选种和测试顺序也会影响结果，不能外推正式赛胜率。JSON 的 clean_n 和 clean_points 仅含双方各席均无异常的场对。changes 按顺序保存配对数 n、分差总和 points、粗比分差 raw_delta 和文件变化标记，n 为零时无配对结论。",
    ]
    for game, title in GAMES.items():
        group = data[game]
        rows = group["rows"]
        c = Counter()
        for r in rows:
            c.update(r["counts"])
        changes = [v for r in rows for v in r["changes"]]
        pairs = c["gain"] + c["flat"] + c["loss"]
        worst = max(rows, key=lambda r: r["counts"].get("fault", 0))
        values = [v["points"] / v["n"] for v in changes if v["n"]]
        lines.extend([
            "", f"## {title}", "",
            f"{len(rows)} 个任务、{c['starts']} 次启动。{c['raw']} 条记录扣除跨轮 {c['carry']} 和同轮重复 {c['repeat']}，剩 {c['games']} 场，全部找到回放，含服务 {c['service']} 场。全局 {group['distinct']} 个指纹，其中 {group['archived']} 个能定位到版本目录。新提交 {c['submission']} 版中 {c['untested']} 版未见练习，终版有练习的任务 {c['final']}/{len(rows)}。",
            "",
            f"{c['fault_games']} 场有异常练习席，合计 {c['fault']}/{c['seats']} 席，其中超时 {c['seat_timeout']} 席、程序错误 {c['seat_error']} 席。{worst['stage']} {worst['player']} 占 {worst['counts']['fault']} 个异常席。另有服务失败 {c['failed']} 次（超时 {c['timeouts']}，子进程报错 {c['failed']-c['timeouts']}）。随后同版正常 / 仅他版正常 / 未见正常为 {c['same']} / {c['other']} / {c['unresolved']}。",
            "",
            f"排除多练习席 {c['multi']} 场、无可识别练习席 {c['none']} 场，留 {c['eligible']} 场。{c['edges']} 次相邻改版中，粗比升 / 平 / 降为 {c['weak_up']} / {c['weak_flat']} / {c['weak_down']}。共同条件 {c['shared']} 对，排除时间重叠 {c['overlap']}、执行内容相同 {c['unchanged']}，余 {pairs} 对，覆盖 {c['matched']} 次改版，{c['edges']-c['matched']} 次缺配对。粗比与配对方向相反 {c['flip']} 次。",
            "",
            f"按改版计，升 / 平 / 降为 {c['up']} / {c['even']} / {c['down']}，均值 {summary(changes)} 分，中位数 {median(values):+.2f} 分。按场对计，升 / 平 / 降为 {c['gain']} / {c['flat']} / {c['loss']}，均值 {c['points']/pairs:+.2f} 分，获胜从 {c['win_before']}/{pairs} 到 {c['win_after']}/{pairs}。",
            "",
        ])
        clean = [dict(n=v["clean_n"], points=v["clean_points"]) for v in changes if v["clean_n"]]
        lines.extend([f"再排除任一席出现异常的场对，剩 {sum(v['n'] for v in clean)} 对，覆盖 {len(clean)} 次改版，改版均值 {summary(clean)} 分。", ""])
        for label, src, kit in [("源文件变化且装备文件未变", True, False),
                                ("源文件和装备文件均变", True, True),
                                ("未检出上述源文件变化", False, None)]:
            subset = [v for v in changes if v["n"] and v["source"] == src
                      and (kit is None or v["kit"] == kit)]
            if subset:
                lines.append(f"- {label}有 {len(subset)} 次改版、{sum(v['n'] for v in subset)} 对，改版均值 {summary(subset)} 分。")
        lines.extend(["", "源文件变化按常见 C/C++ 源文件和头文件指纹判断，装备按 loadout.json 判断。每行方向按配对改版计，破折号表示无配对。", "",
                      "|轮次与选手|场|练过/档|未练/新提交|终版练过|异常/席|服务失败|后续同/他/无|配对改版/全部|场对|升/平/降|均分差|",
                      "|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|"])
        for row in rows:
            s = Counter(row["counts"])
            lines.append(f"|{row['stage']} {row['player']}|{s['games']}|{s['tested']}/{s['versions']}|{s['untested']}/{s['submission']}|{'是' if s['final'] else '否'}|{s['fault']}/{s['seats']}|{s['failed']}|{s['same']}/{s['other']}/{s['unresolved']}|{s['matched']}/{s['edges']}|{s['gain']+s['flat']+s['loss']}|{s['up']}/{s['even']}/{s['down']}|{summary(row['changes'])}|")
    lines.extend(["", "## 复核", "",
                  "运行 `python -m analysis.practice_legacy` 检查[逐任务与逐改版数据](practice_legacy.json)的"
                  "覆盖、配对分差和统计关系。追加 `--write` 重建报告。配对条件、逐场异常与源码变化"
                  "已从本地回放和版本存档提取，公开汇总不含原始文件，不能独立重做筛选。"])
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write", action="store_true")
    args = parser.parse_args()
    body = render(json.loads(DATA.read_bytes()))
    if args.write:
        REPORT.write_text(body, encoding="utf-8", newline="\n")
    elif REPORT.read_text(encoding="utf-8") != body:
        raise SystemExit("Practice report differs from aggregate")
    print("Practice totals and report OK")


if __name__ == "__main__":
    main()
