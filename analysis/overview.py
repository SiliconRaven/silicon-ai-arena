"""Compare change-weighted and coding-task-weighted results on matched practice data."""
import argparse
from fractions import Fraction
import json
from pathlib import Path
from statistics import mean

from . import practice_legacy, practice_modern


HERE = Path(__file__).resolve().parent
START = "<!-- practice-summary -->"
END = "<!-- /practice-summary -->"


def tasks(game):
    rows = json.loads((HERE.parent / "coding/records" / f"{game}.json").read_bytes())
    # A coding task can have several launches, then appear on multiple leaderboards.
    result = {}
    for row in rows:
        if game == "element" and row["player"] == "helium":
            continue
        key = tuple(row["coding_round_ids"])
        result.setdefault(key, (row["stage"], row["player"]))
    ids = [launch for group in result for launch in group]
    if not all(result) or len(ids) != len(set(ids)) or len(result) != len(set(result.values())):
        raise ValueError(f"{game} 编程任务或启动重复")
    return result


def modern(game, data):
    grouped = tasks(game)
    records = json.loads((HERE.parent / "coding/records" / f"{game}.json").read_bytes())
    # Archived sequences use first appearance order, including the supplementary entrant.
    ids = dict.fromkeys(i for row in records for i in row["coding_round_ids"])
    copies, sequences = data[game]
    counts = {i: practice_modern.measure(seq, cp, game)
              for i, cp, seq in zip(ids, copies, sequences, strict=True)}
    for launches in grouped:
        changes = []
        for i in launches:
            sample = counts[i]
            changes.extend(k[1] for k, n in sample.items() if isinstance(k, tuple) and k[0] == "delta"
                           for _ in range(n))
        if len(changes) != sum(counts[i]["S"] for i in launches):
            raise ValueError("严格组的分差数量不符")
        yield changes


def legacy(game, data, fixed_kit=False):
    expected = set(tasks(game).values())
    for row in data[game]["rows"]:
        expected.remove((row["stage"], row["player"]))
        yield [Fraction(c["points"]) / c["n"] for c in row["changes"]
               if c["n"] and c["source"] and (not fixed_kit or not c["kit"])]
    if expected:
        raise ValueError(f"{game} 缺少编程任务")


def describe(series):
    changes = [x for group in series for x in group]
    averages = [mean(group) for group in series if group]

    def signs(xs):
        return " / ".join(str(sum((x > 0) - (x < 0) == sign for x in xs)) for sign in (1, 0, -1))

    return (len(averages), len(series), len(changes), signs(changes), mean(changes),
            signs(averages), mean(averages))


def table():
    old = json.loads(practice_legacy.DATA.read_bytes())
    practice_legacy.validate(old)
    new = json.loads((HERE / "practice_modern.json").read_bytes())
    lines = [
        "| 游戏 | 有对照的任务 | 改版数 | 改版升 / 平 / 降 | 改版等权分差 | 任务升 / 平 / 降 | 任务等权分差 |",
        "|---|---:|---:|---:|---:|---:|---:|",
    ]
    for game, label, fixed_kit in (("chain", "链球", False), ("element", "元素", False),
                                  ("mech", "机甲", False), ("mech", "其中装备未变", True),
                                  ("knockback", "击退", False)):
        current = game in ("chain", "element")
        groups = list(modern(game, new) if current else legacy(game, old, fixed_kit))
        used, total, edits, signs, delta, grouped_signs, grouped_delta = describe(groups)
        link = "PRACTICE_MODERN.md" if current else "PRACTICE_LEGACY.md"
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
