"""Audit the anonymized practice aggregates and render their Chinese report."""
import json
from collections import Counter
from statistics import mean, median

from analysis import HERE

from analysis.datasets import load_records

GAMES = {"mech": "机甲大战", "knockback": "击退擂台"}


# Compact keys are private to the report calculations.
FIELDS = {
    "starts": "run_count",
    "raw": "raw_match_count",
    "carry": "inherited_match_count",
    "repeat": "repeated_match_count",
    "games": "match_count",
    "replay": "replay_count",
    "service": "service_match_count",
    "single": "single_focus_match_count",
    "multi": "multiple_focus_match_count",
    "none": "no_focus_match_count",
    "eligible": "eligible_match_count",
    "seats": "focus_seat_count",
    "fault_games": "faulty_match_count",
    "fault": "faulty_seat_count",
    "seat_timeout": "timeout_seat_count",
    "seat_error": "program_error_seat_count",
    "failed": "failed_request_count",
    "timeouts": "timeout_request_count",
    "same": "same_version_recovery_count",
    "other": "other_version_recovery_count",
    "unresolved": "no_recovery_count",
    "versions": "version_count",
    "tested": "tested_version_count",
    "submission": "new_submission_count",
    "untested": "untested_submission_count",
    "final": "final_version_tested",
    "single_versions": "single_focus_version_count",
    "edges": "revision_count",
    "matched": "matched_revision_count",
    "shared": "candidate_pair_count",
    "overlap": "overlapping_pair_count",
    "unchanged": "unchanged_pair_count",
    "gain": "improved_pair_count",
    "flat": "tied_pair_count",
    "loss": "declined_pair_count",
    "win_before": "wins_before",
    "win_after": "wins_after",
    "points": "score_delta_sum",
    "code_pairs": "source_changed_pair_count",
    "other_pairs": "source_unchanged_pair_count",
    "code_delta": "source_changed_score_delta_sum",
    "up": "improved_revision_count",
    "even": "tied_revision_count",
    "down": "declined_revision_count",
    "weak_up": "unpaired_improved_revision_count",
    "weak_flat": "unpaired_tied_revision_count",
    "weak_down": "unpaired_declined_revision_count",
    "flip": "opposite_direction_count",
}


def tasks(game):
    source = HERE.parent / "coding" / "records" / f"{game}.json"
    result = {}
    for item in json.loads(source.read_bytes()):
        ids = item["coding_round_ids"]
        result.setdefault(ids[0], dict(task_id=ids[0], run_ids=ids,
                                       player_id=item["player"], stage=item["stage"]))
        if result[ids[0]]["run_ids"] != ids:
            raise ValueError(f"{game}: inconsistent runs")
    return result


def decode_delta(row):
    count = row["matched_games"]
    clean = row["clean_matched_games"]
    if type(count) is not int or type(clean) is not int or not 0 <= clean <= count:
        raise ValueError("Invalid pair count")
    for prefix, size in (("", count), ("clean_", clean)):
        total = row[prefix + "score_delta_sum"]
        if (total is None) != (size == 0):
            raise ValueError("Missing or unexpected score")
        if row[prefix + "score_delta_mean"] != (round(total / size, 8) if size else None):
            raise ValueError("Invalid mean")
    total = row["score_delta_sum"]
    direction = None if not count else "up" if total > 0 else "down" if total < 0 else "flat"
    if row["direction"] != direction:
        raise ValueError("Invalid direction")
    if any(type(row[k]) is not bool for k in ("source_changed", "loadout_changed")):
        raise ValueError("Invalid file flags")
    # Only the internal accumulators use zero for empty sums.
    return dict(n=count, points=total if count else 0, clean_n=clean,
                clean_points=row["clean_score_delta_sum"] if clean else 0,
                kit=row["loadout_changed"], source=row["source_changed"],
                raw_delta=row["unpaired_score_delta_mean"])


def decode(game, practice, revisions):
    summaries = [r for r in practice if r["record_type"] == "game_summary"]
    if len(summaries) != 1:
        raise ValueError("Expected one game summary")
    summary = summaries[0]
    expected = tasks(game)
    if not 0 <= summary["archived_version_count"] <= summary["distinct_version_count"]:
        raise ValueError("Invalid game summary")
    rows = {}
    for record in practice:
        if record is summary:
            continue
        key = record["task_id"]
        if (key in rows or record["record_type"] != "task_summary" or key not in expected
                or any(record[k] != v for k, v in expected[key].items())):
            raise ValueError(f"Invalid task {key}")
        counts = {k: record[name] for k, name in FIELDS.items()}
        for name, value in counts.items():
            if name in ("points", "code_delta"):
                continue
            if name == "final":
                if type(value) is not bool:
                    raise ValueError("Invalid final flag")
            elif type(value) is not int or value < 0:
                raise ValueError(f"Invalid count {name}")
        counts["final"] = int(counts["final"])
        for name, size in [("points", counts["code_pairs"] + counts["other_pairs"]),
                           ("code_delta", counts["code_pairs"])]:
            if (counts[name] is None) != (size == 0):
                raise ValueError("Invalid aggregate score")
            if not size:
                counts[name] = 0
        if counts["starts"] != len(record["run_ids"]):
            raise ValueError("Invalid run count")
        rows[key] = dict(player=record["player_id"], stage=record["stage"], counts=counts, changes=[])
    if rows.keys() != expected.keys():
        raise ValueError(f"{game}: missing task")
    if any(type(r["revision_index"]) is not int or not isinstance(r["task_id"], str) for r in revisions):
        raise ValueError("Invalid revision key")
    for item in sorted(revisions, key=lambda r: (r["task_id"], r["revision_index"])):
        key = item["task_id"]
        if (item["record_type"] != "revision" or key not in rows
                or item["stage"] != rows[key]["stage"] or item["player_id"] != rows[key]["player"]
                or item["run_id"] not in expected[key]["run_ids"]
                or item["revision_index"] != 1 + len(rows[key]["changes"])):
            raise ValueError(f"Invalid revision {key}")
        rows[key]["changes"].append(decode_delta(item))
    return dict(archived=summary["archived_version_count"], distinct=summary["distinct_version_count"],
                rows=[rows[key] for key in expected])


def load():
    data = {game: decode(game, load_records(game, "practice"), load_records(game, "revisions"))
            for game in GAMES}
    validate(data)
    return data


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
                (pairs, c["code_pairs"] + c["other_pairs"]),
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


def sections(data):
    validate(data)
    result = {}
    notes = [
        "## 版本与配对口径",
        "",
        "按首次出现的比赛 ID 归属轮次，先排除跨轮带入，再合并同轮续跑和补时。终版指最后一次启动的 practice.final 主提交。",
        "",
        "版本按程序指纹区分，表内档数含带入版本。练过指本轮新场次中有对应版本的非基线、非旧版陪练席，可能包括自建陪练。新提交指首次记录时间不早于本轮启动、来源含 submission 的版本，可能包括轮询截取的中间状态。未练仅表示没在这些席位出现。",
        "",
        "逐场从回放核对种子及名次。异常席指 faults 非空或 program_errors 非零，超时与程序错误可重叠。服务失败另计。每个异常席或失败请求结束后，在同任务找无异常的练习席，优先计同指纹再现，其次计仅其他版本，最后计未见。多次异常可能共用一次后续记录，无法断言修复，也不能将超时直接归因于策略。",
        "",
        "改版比较只用恰有一个上述练习席的场次。按首次开赛给不同版本排序，相邻版本构成一次比较，可能跨分支。粗比用各自所有单席练习均分。严格比较固定本地或服务环境、原生镜像字段、规则和版本、地图与出生信息、种子、时限、队伍和座位、其余各席二进制指纹与装备。每个版本每个条件取首次，排除前场尚未结束以及本席二进制和装备均相同的配对。",
        "",
        "分差为后版减前版。每次改版先对配对分差取平均，再按改版等权汇总。胜指机甲队伍获胜或击退名列第一。相邻版本会复用场次，选种和测试顺序也会影响结果，不能外推正式赛胜率。逐改版数据中，matched_games 为配对数，score_delta_sum 为分差总和，unpaired_score_delta_mean 为粗比均分差。clean_ 前缀只计双方各席均无异常的场对。无配对时，配对分差和方向均为空。",
    ]
    for game, title in GAMES.items():
        lines = list(notes)
        if game == "mech":
            lines.extend(["", "机甲第二轮兼做单人双机，按编程任务只计一次。单人双机不另推断交卷覆盖。"])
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
            "", "## 练习覆盖与改版结果", "",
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
        lines.extend(["", "### 数据复核", "",
                  "统一命令检查[逐任务数据](data/practice.json)和[逐改版数据](data/revisions.json)的"
                  "覆盖、配对分差和统计关系。配对条件、逐场异常与源码变化"
                  "已从本地回放和版本存档提取，公开汇总不含原始文件，不能独立重做筛选。"])
        result[title] = "\n".join(lines)
    return result


if __name__ == "__main__":
    from .practice import main
    main()
