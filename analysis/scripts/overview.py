"""Compare change-weighted and coding-task-weighted results on matched practice data."""
import argparse
from fractions import Fraction
import json

from analysis import HERE
from statistics import mean

from .datasets import coding_records, load_records


# Late Element entries have practice data but no rank, so the overview leaves them out.
SUPPLEMENTS = ("helium", "opus56")
START = "<!-- practice-summary -->"
END = "<!-- /practice-summary -->"


def tasks(game, include_supplement=False):
    rows = coding_records(game)
    # A coding task can have several launches, then appear on multiple leaderboards.
    result = {}
    for row in rows:
        if not include_supplement and game == "element" and row["player"] in SUPPLEMENTS:
            continue
        key = tuple(row["coding_round_ids"])
        result.setdefault(key, (row["stage"], row["player"]))
    ids = [launch for group in result for launch in group]
    if not all(result) or len(ids) != len(set(ids)) or len(result) != len(set(result.values())):
        raise ValueError(f"{game} 编程任务或启动重复")
    return result


def by_task(game, records, fixed_kit=False):
    """Keep empty tasks in the denominator. Count each change once, independent of file order."""
    owners = {runs[0]: (runs, stage, player)
              for runs, (stage, player) in tasks(game, include_supplement=True).items()}
    changes = {ids[0]: [] for ids in tasks(game)}
    seen = {key: set() for key in owners}
    for row in records:
        key, index = row["task_id"], row["revision_index"]
        if key not in owners or type(index) is not int or index < 1 or index in seen[key]:
            raise ValueError(f"{game}: 改版编号或编程任务无效")
        seen[key].add(index)
        runs, stage, player = owners[key]
        if (row["record_type"] != "revision" or row["run_id"] not in runs
                or (row["stage"], row["player_id"]) != (stage, player)
                or type(row["source_changed"]) is not bool or type(row["loadout_changed"]) is not bool):
            raise ValueError(f"{game}/{key}: 改版归属或文件变更标志无效")
        n = row["matched_games"]
        total, average, direction = row["score_delta_sum"], row["score_delta_mean"], row["direction"]
        if type(n) is not int or n < 0:
            raise ValueError("配对局数无效")
        if n == 0:
            if (total, average, direction) != (None, None, None):
                raise ValueError("无配对的修改不能标注分差和方向")
            continue
        if type(total) not in (int, float) or type(average) not in (int, float):
            raise ValueError("缺少配对分差")
        # Aggregate exact score units, never the rounded display means.
        delta = Fraction(str(total)) / n
        if (average != round(total / n, 8)
                or direction != ("up" if delta > 0 else "down" if delta < 0 else "flat")):
            raise ValueError(f"{game}/{key}: 分差与改版方向不一致")
        if key in changes and row["source_changed"] and not (fixed_kit and row["loadout_changed"]):
            changes[key].append(delta)
    if any(indices != set(range(1, len(indices)+1)) for indices in seen.values()):
        raise ValueError(f"{game}: 改版编号不连续")
    return list(changes.values())


def describe(series):
    changes = [x for group in series for x in group]
    averages = [mean(group) for group in series if group]

    def signs(xs):
        return " / ".join(str(sum((x > 0) - (x < 0) == sign for x in xs)) for sign in (1, 0, -1))

    return (len(averages), len(series), len(changes), signs(changes), mean(changes),
            signs(averages), mean(averages))


def table():
    lines = [
        "| 游戏 | 有对照的任务 | 改版数 | 改版升 / 平 / 降 | 改版等权分差 | 任务升 / 平 / 降 | 任务等权分差 |",
        "|---|---:|---:|---:|---:|---:|---:|",
    ]
    for game, label, fixed_kit in (("chain", "链球大战", False), ("element", "元素反应乱斗", False),
                                  ("mech", "机甲大战", False), ("mech", "机甲中装备未变", True),
                                  ("knockback", "击退擂台", False)):
        groups = by_task(game, load_records(game, "revisions"), fixed_kit)
        used, total, edits, signs, delta, grouped_signs, grouped_delta = describe(groups)
        link = f"game/{game}/PRACTICE.md"
        lines.append(f"| [{label}]({link}) | {used} / {total} | {edits} | {signs} | {float(delta):+.4f} "
                     f"| {grouped_signs} | {float(grouped_delta):+.4f} |")
    return "\n".join(lines)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write", action="store_true")
    args = parser.parse_args(argv)
    report = HERE / "README.md"
    text = report.read_text(encoding="utf-8")
    if text.count(START) != 1 or text.count(END) != 1 or text.index(START) >= text.index(END):
        raise ValueError("未找到唯一的练习对比表")
    first = text.split(START)[0]
    last = text.split(END)[1]
    result = f"{first}{START}\n\n{table()}\n\n{END}{last}"
    if args.write:
        report.write_text(result, encoding="utf-8", newline="\n")
    elif result != text:
        parser.exit(1, "分析首页的练习对比表与公开数据不一致。\n")
    print("练习改版与编程任务两种权重核对通过。")


if __name__ == "__main__":
    main()
